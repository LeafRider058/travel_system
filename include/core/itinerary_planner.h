// include/core/itinerary_planner.h
// 功能：带时间预算、时间窗与必访约束的定向越野行程求解器（Orienteering Problem with Time Windows）。
//       提供同一接口下的两种手写算法，便于最优性与实测耗时对比：
//         1) BranchAndBound：回溯 + 分支限界精确求解（保证在结点上限内求得最优解）
//         2) GreedyInsert2Opt：必访插入 + 单位收益比贪心插入 + 非对称 2-opt 精修（启发式，毫秒级）
// 时间复杂度：
//   - 矩阵预计算：O(K * (V + E) log V)（K 为候选点数，<= 12~16）
//   - BranchAndBound：最坏 O(K!)，经时间窗/预算/必访上界/分数上界剪枝后 K<=10 为毫秒级
//   - GreedyInsert2Opt：O(K^3)（每次 2-opt 反转均整体重估非对称回路与时间窗）
// 空间复杂度：O(K^2 + V)
// 边界条件：空图、非法起点、候选集为空、预算 <= 0、不可达候选点、严苛时间窗无解、
//           returnToStart 为真/假、单点往返。
// 约束说明：核心层严禁使用 std::sort / std::priority_queue / std::unordered_map /
//           std::map / std::set / std::string::find / std::vector。
#pragma once

#include "common/types.h"
#include "core/route_types.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"

namespace ts {

enum class ItineraryAlgorithm {
    BranchAndBound,
    GreedyInsert2Opt,
};

inline const char* itineraryAlgorithmName(ItineraryAlgorithm a) {
    switch (a) {
        case ItineraryAlgorithm::BranchAndBound: return "分支限界(OPTW精确解)";
        case ItineraryAlgorithm::GreedyInsert2Opt: return "贪心插入+非对称2-opt";
    }
    return "?";
}

struct ItineraryCandidate {
    NodeId nodeId = kInvalidNode;
    double reward = 10.0;                 // 兴趣得分
    double staySeconds = 900.0;           // 建议停留时长（秒）
    double openClockSeconds = 0.0;        // 开放/时间窗起点（秒，0 表示不限）
    double closeClockSeconds = 86400.0;   // 开放/时间窗终点（秒，86400 表示全天）
    bool mandatory = false;               // 是否必访
    bool isMeal = false;                  // 是否为中途餐饮点
};

struct ItineraryStopSchedule {
    int candidateIndex = -1;              // -1 表示起点或终点回程
    NodeId nodeId = kInvalidNode;
    double arriveClockSeconds = 0.0;      // 到达时刻（秒）
    double waitSeconds = 0.0;             // 早于时间窗产生的等待时长（秒）
    double staySeconds = 0.0;             // 停留时长（秒）
    double departClockSeconds = 0.0;      // 离开时刻（秒）
    double legDistance = 0.0;             // 上一站到本站的真实路网距离（米）
    double legTravelSeconds = 0.0;        // 上一站到本站的真实路网通行时间（秒）
    uint8_t primaryMode = kModeWalk;      // 本段主要通行方式
    bool mandatory = false;
    bool isMeal = false;
};

struct ItineraryResult {
    bool ok = false;
    bool optimal = false;
    double totalReward = 0.0;
    int mandatoryCovered = 0;
    int mandatoryTotal = 0;
    double totalTravelSeconds = 0.0;
    double totalWaitSeconds = 0.0;
    double totalStaySeconds = 0.0;
    double totalElapsedSeconds = 0.0;     // 含路程、等待、停留的总耗时（秒）
    double totalDistance = 0.0;           // 真实路网总距离（米）
    long long explored = 0;               // 搜索结点数 / 评估次数
    long long pruned = 0;                 // 剪枝分支数 / 无效候选跳过数
    double micros = 0.0;                  // 算法求解耗时（微秒，不含图展开）
    ArrayList<ItineraryStopSchedule> stops;
    ArrayList<NodeId> fullPath;           // 展开后的完整真实路网节点序列
    ArrayList<uint8_t> fullModes;         // fullPath[i] -> fullPath[i+1] 通行方式
};

class ItineraryPlanner {
public:
    ItineraryPlanner() = default;
    explicit ItineraryPlanner(const DirectedGraph* graph) { setGraph(graph); }

    void setGraph(const DirectedGraph* graph);
    void setProfile(const TransportProfile& p) { profile_ = p; }
    void setMetric(Metric m) { metric_ = m; }
    void setModeMask(uint8_t mask) { modeMask_ = mask; }
    void setFastMode(uint8_t fastMode) { fastMode_ = fastMode; }
    void setDepartClock(double seconds) { departClock_ = seconds; }
    void setBudgetSeconds(double seconds) { budgetSeconds_ = seconds; }
    void setReturnToStart(bool enable) { returnToStart_ = enable; }
    void setMaxStops(int maxStops) { maxStops_ = maxStops; }
    void setNodeLimit(long long limit) { nodeLimit_ = limit; }

    bool prepare(NodeId startNode, const ArrayList<ItineraryCandidate>& candidates);
    ItineraryResult solve(ItineraryAlgorithm algo);

    int candidateCount() const { return candidates_.size(); }
    NodeId startNode() const { return startNode_; }

private:
    static constexpr double kInfCost = 1e18;

    bool isReachable(int fromIdx, int toIdx) const;
    double matTime(int fromIdx, int toIdx) const;
    double matDist(int fromIdx, int toIdx) const;
    RouteResult computeLeg(NodeId fromNode, NodeId toNode, double clockSeconds) const;

    // 整体评估一个候选点下标序列（元素取值 0..K-1，不含起点 0）是否满足时间窗与总预算
    bool evaluateOrder(const ArrayList<int>& order,
                       double* outElapsed,
                       double* outReward,
                       int* outMandatory) const;

    ItineraryResult solveBranchAndBound();
    void dfs(int curMatIdx,
             double curClock,
             int depth,
             int mandCnt,
             double score);

    ItineraryResult solveGreedyInsert2Opt();
    void greedyFill(ArrayList<int>& order, ArrayList<char>& used, bool mandatoryOnly,
                    long long* explored, long long* pruned) const;

    bool buildFullScheduleAndPath(const ArrayList<int>& order, ItineraryResult* res) const;

    const DirectedGraph* graph_ = nullptr;
    TransportProfile profile_;
    Metric metric_ = Metric::MultimodalTime;
    uint8_t modeMask_ = kModeWalk | kModeShuttle;
    uint8_t fastMode_ = kModeShuttle;
    double departClock_ = 9.0 * 3600.0;
    double budgetSeconds_ = 150.0 * 60.0;
    bool returnToStart_ = true;
    int maxStops_ = 8;
    long long nodeLimit_ = 1500000;

    NodeId startNode_ = kInvalidNode;
    ArrayList<ItineraryCandidate> candidates_;
    int matDim_ = 0;                      // K + 1，0 为起点，1..K 为候选点
    ArrayList<double> timeMat_;           // matDim_ * matDim_
    ArrayList<double> distMat_;           // matDim_ * matDim_
    int mandatoryTotal_ = 0;

    // BranchAndBound 搜索工作区
    ArrayList<int> curOrder_;
    ArrayList<int> bestOrder_;
    ArrayList<char> used_;
    int bestMand_ = -1;
    double bestScore_ = -1.0;
    double bestElapsed_ = kInfCost;
    long long explored_ = 0;
    long long pruned_ = 0;
    bool hitLimit_ = false;
};

}  // namespace ts
