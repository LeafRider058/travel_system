// include/core/multimodal.h
// 多交通工具混合最短时间：分层图（状态扩展）建模
// 状态 = (节点, 交通层)。层 0 = 慢行（步行），层 1 = 快行（自行车 / 电瓶车）
// 同层沿边移动代价 = 该层方式的实际通行时间；跨层（取车 / 还车 / 候车）代价 = 换乘惩罚
#pragma once

#include "common/types.h"
#include "core/route_types.h"
#include "ds/array_list.h"
#include "ds/binary_heap.h"
#include "ds/directed_graph.h"

namespace ts {

class MultiModalSolver {
public:
    explicit MultiModalSolver(const DirectedGraph* graph = nullptr);

    void setGraph(const DirectedGraph* graph);
    void setProfile(const TransportProfile& profile) { profile_ = profile; }
    // fastMode 为快行层使用的通行方式（校园 kModeBike，景区 kModeShuttle）
    void setFastMode(uint8_t fastMode) { fastMode_ = fastMode; }

    // 返回节点序列与每段通行方式；cost 为总时间（秒）
    RouteResult solve(NodeId source, NodeId target, double clockSeconds);

    // 单源分层图最短时间（供多点回路在混合交通模式下建代价矩阵）
    void singleSource(NodeId source, double clockSeconds, ArrayList<double>* outDist);

    int stateCount() const { return graph_ ? graph_->nodeCount() * 2 : 0; }

private:
    double edgeTime(NodeId u, int arc, uint8_t mode, double clockSeconds) const;
    bool nodeHasFastArc(NodeId u) const;
    double switchPenalty(int fromLayer) const;

    const DirectedGraph* graph_ = nullptr;
    TransportProfile profile_;
    uint8_t fastMode_ = kModeBike;
    MinIndexHeap heap_;
    ArrayList<double> dist_;
    ArrayList<int> prevState_;
    ArrayList<int> prevArc_;
    ArrayList<uint8_t> stateMode_;
    ArrayList<char> done_;
};

}  // namespace ts
