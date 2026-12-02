// include/core/tsp.h
// 多点途经回路（起点 → 多目标 → 起点）：三种算法对比
//   1) 回溯 + 分支限界（最优解）
//   2) 状压 DP（Held-Karp，最优解）
//   3) 最近邻 + 2-opt（启发式，近似解）
#pragma once

#include "common/types.h"
#include "core/route_types.h"
#include "core/shortest_path.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"

namespace ts {

enum class TspAlgorithm {
    BranchAndBound,
    HeldKarp,
    NearestNeighbor2Opt,
};

inline const char* tspAlgorithmName(TspAlgorithm a) {
    switch (a) {
        case TspAlgorithm::BranchAndBound: return "回溯+分支限界";
        case TspAlgorithm::HeldKarp: return "状压DP(Held-Karp)";
        case TspAlgorithm::NearestNeighbor2Opt: return "最近邻+2-opt";
    }
    return "?";
}

struct TspResult {
    ArrayList<NodeId> route;  // 闭环：起点 … 起点（末元素与首元素相同）
    double cost = 0.0;
    bool optimal = false;     // 是否保证最优
    long long explored = 0;   // B&B 搜索结点数 / DP 状态数 / 2-opt 改进次数
    long long pruned = 0;     // B&B 被剪枝的分支数
    double micros = 0.0;
};

class TspPlanner {
public:
    TspPlanner() = default;
    explicit TspPlanner(const DirectedGraph* graph) { setGraph(graph); }

    void setGraph(const DirectedGraph* graph);
    void setProfile(const TransportProfile& p) { profile_ = p; }
    void setMetric(Metric m) { metric_ = m; }
    void setModeMask(uint8_t m) { modeMask_ = m; }
    void setClock(double seconds) { clockSeconds_ = seconds; }
    // 分支限界搜索结点上限（防止大规模实例跑飞，超出则标记为次优）
    void setNodeLimit(long long limit) { nodeLimit_ = limit; }

    Metric metric() const { return metric_; }
    uint8_t modeMask() const { return modeMask_; }
    double clockSeconds() const { return clockSeconds_; }

    // points[0] 为起点，其余为目标点（k 个目标 => points.size() = k+1）
    bool buildMatrix(const ArrayList<NodeId>& points);
    int pointCount() const { return points_.size(); }
    double cost(int i, int j) const { return matrix_[i * points_.size() + j]; }
    const ArrayList<NodeId>& points() const { return points_; }

    TspResult solve(TspAlgorithm algo);

    // 把矩阵上的一条点序展开成真实路网节点序列（供 UI 高亮）
    bool expandRoute(const ArrayList<int>& order, ArrayList<NodeId>* outPath, double* outCost) const;

private:
    TspResult solveBranchAndBound();
    TspResult solveHeldKarp();
    TspResult solveNearestNeighbor2Opt();

    void dfs(int cur, int visitedCount, double cost);
    double lowerBound(int cur, int visitedCount) const;

    const DirectedGraph* graph_ = nullptr;
    TransportProfile profile_;
    Metric metric_ = Metric::Time;
    uint8_t modeMask_ = kModeWalk;
    double clockSeconds_ = 8 * 3600.0;

    ArrayList<NodeId> points_;
    ArrayList<double> matrix_;
    ArrayList<double> legDist_;   // 每对点的真实距离（米），用于展示

    ShortestPathSolver solver_;

    // B&B 状态
    ArrayList<int> bestOrder_;
    ArrayList<int> stackOrder_;
    ArrayList<char> visited_;
    double bestCost_ = 0.0;
    long long explored_ = 0;
    long long pruned_ = 0;
    long long nodeLimit_ = 50000000;
    int targetCount_ = 0;
};

}  // namespace ts
