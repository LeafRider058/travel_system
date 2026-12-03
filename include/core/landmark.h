// include/core/landmark.h
// ALT（A* + Landmarks + Triangle inequality）地标下界索引
//
// 思路：预先选若干「地标」点，算出每个地标到全图各点的最短路，查询时用三角不等式
//       得到当前点到终点的下界：
//           d(L,t) <= d(L,v) + d(v,t)   =>   d(v,t) >= d(L,t) - d(L,v)
//           d(v,L) <= d(v,t) + d(t,L)   =>   d(v,t) >= d(v,L) - d(t,L)
//       把所有地标两条式子取最大值，就是比「直线距离」紧得多的可采纳启发值。
//
// 关键设计（保证可采纳性）：
//   1. 建表用「乐观权重」——距离度量直接用边长；时间度量用 边长 / 设计速度，
//      忽略拥挤度（c<=1）与限速折减。因实际通行时间恒 >= 该乐观值，故下界永远成立，
//      不需要因为时钟/拥挤度变化而重建表。
//   2. 建表不按通行方式掩码过滤（全弧参与）。可用弧越多最短路越短，故对任意受限掩码
//      仍是下界。
//   3. 有向图必须双向建表：正向表给 d(L,v)，反向表给 d(v,L)。只用正向会在有向图上
//      破坏可采纳性。
//
// 复杂度：建表 O(K*(V+E)logV)（K 为地标数，默认 8），查询 O(K)。
#pragma once

#include "common/types.h"
#include "core/route_types.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"

namespace ts {

class LandmarkIndex {
public:
    // 构建索引。landmarkCount 建议 4~8；超过 16 收益递减。
    // profile + modeMask 决定时间度量的「乐观速度」= min(设计速度, 该掩码下的最高方式速度)，
    // 也就是拥挤度取 1 时的真实速度。表按掩码建，才能拿到紧的下界；
    // 不同掩码查询需各自一份索引（调用方按掩码缓存即可）。
    bool build(const DirectedGraph& graph, int landmarkCount, const TransportProfile& profile,
               uint8_t modeMask);

    bool ready() const { return ready_; }
    int landmarkCount() const { return landmarks_.size(); }
    int nodeCount() const { return nodeCount_; }
    const ArrayList<NodeId>& landmarks() const { return landmarks_; }
    double buildMicros() const { return buildMicros_; }

    // 可采纳下界：0 <= lowerBound(v,t) <= 真实最优代价(v -> t)
    double lowerBound(NodeId v, NodeId target, Metric metric) const;

    void clear();

private:
    // 乐观权重：距离=边长；时间=边长/设计速度
    double optimisticWeight(int arc, Metric metric) const;
    // 正向：以 src 为源，沿出弧松弛（得到 src -> v）
    void dijkstraForward(NodeId src, Metric metric, double* dist);
    // 反向：以 src 为源，沿入弧松弛（得到 v -> src）
    void dijkstraBackward(NodeId src, Metric metric, double* dist);
    void buildReverseAdjacency();

    const DirectedGraph* graph_ = nullptr;
    bool ready_ = false;
    int nodeCount_ = 0;
    double capSpeed_ = 1.4;  // 当前掩码下的最高通行速度（时间度量的乐观速度上限）
    uint8_t modeMask_ = 0;
    ArrayList<NodeId> landmarks_;
    // 下标 = metricSlot * nodeCount_ + node，metricSlot: 0=Distance, 1=Time
    ArrayList<double> fwdDist_;
    ArrayList<double> bwdDist_;
    double buildMicros_ = 0.0;

    // 反向邻接表（链式，与正向图同构）
    ArrayList<int> revHead_;
    ArrayList<int> revNext_;
    ArrayList<int> revArc_;
};

}  // namespace ts
