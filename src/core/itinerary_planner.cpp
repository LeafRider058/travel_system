// src/core/itinerary_planner.cpp
// 功能：带时间预算、时间窗与必访约束的定向越野行程求解器（BranchAndBound / GreedyInsert2Opt）。
// 时间复杂度：矩阵预计算 O(K * (V + E) log V)；BranchAndBound 最坏 O(K!)（带多重上界剪枝）；
//             GreedyInsert2Opt O(K^3)（每次反转整体重估非对称时间窗）。
// 空间复杂度：O(K^2 + V)
// 边界条件：空图、非法起点、预算 <= 0、候选为空、不可达边、时间窗冲突、非对称有向图。
#include "core/itinerary_planner.h"

#include <chrono>

#include "core/multimodal.h"
#include "core/shortest_path.h"

namespace ts {

void ItineraryPlanner::setGraph(const DirectedGraph* graph) {
    graph_ = graph;
    matDim_ = 0;
    timeMat_.clear();
    distMat_.clear();
    candidates_.clear();
    startNode_ = kInvalidNode;
}

bool ItineraryPlanner::isReachable(int fromIdx, int toIdx) const {
    return matTime(fromIdx, toIdx) < kInfCost * 0.5;
}

double ItineraryPlanner::matTime(int fromIdx, int toIdx) const {
    return timeMat_[fromIdx * matDim_ + toIdx];
}

double ItineraryPlanner::matDist(int fromIdx, int toIdx) const {
    return distMat_[fromIdx * matDim_ + toIdx];
}

RouteResult ItineraryPlanner::computeLeg(NodeId fromNode, NodeId toNode, double clockSeconds) const {
    if (graph_ == nullptr) return RouteResult{};
    if (metric_ == Metric::MultimodalTime) {
        MultiModalSolver mm(graph_);
        mm.setProfile(profile_);
        mm.setFastMode(fastMode_);
        return mm.solve(fromNode, toNode, clockSeconds);
    }
    ShortestPathSolver solver(graph_);
    solver.setProfile(profile_);
    const uint8_t mask = (modeMask_ == kModeNone) ? static_cast<uint8_t>(kModeWalk) : modeMask_;
    return solver.dijkstra(fromNode, toNode, metric_, mask, clockSeconds, true);
}

bool ItineraryPlanner::prepare(NodeId startNode, const ArrayList<ItineraryCandidate>& candidates) {
    matDim_ = 0;
    timeMat_.clear();
    distMat_.clear();
    candidates_.clear();
    mandatoryTotal_ = 0;
    startNode_ = kInvalidNode;

    if (graph_ == nullptr || graph_->nodeCount() <= 0) return false;
    if (startNode < 0 || startNode >= graph_->nodeCount()) return false;
    if (budgetSeconds_ <= 0.0) return false;

    startNode_ = startNode;

    // 过滤非法或与起点重复、或自身重复的候选点，保持确定顺序
    for (int i = 0; i < candidates.size(); ++i) {
        const ItineraryCandidate& c = candidates[i];
        if (c.nodeId < 0 || c.nodeId >= graph_->nodeCount()) continue;
        if (c.nodeId == startNode_) continue;
        bool dup = false;
        for (int j = 0; j < candidates_.size(); ++j) {
            if (candidates_[j].nodeId == c.nodeId) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        ItineraryCandidate clean = c;
        if (clean.staySeconds < 0.0) clean.staySeconds = 0.0;
        if (clean.reward < 0.0) clean.reward = 0.0;
        if (clean.closeClockSeconds < clean.openClockSeconds) {
            clean.closeClockSeconds = clean.openClockSeconds;
        }
        if (clean.mandatory) ++mandatoryTotal_;
        candidates_.pushBack(clean);
    }

    const int n = candidates_.size() + 1;
    matDim_ = n;
    timeMat_.resize(n * n);
    timeMat_.fill(kInfCost);
    distMat_.resize(n * n);
    distMat_.fill(kInfCost);

    ArrayList<NodeId> nodes;
    nodes.reserve(n);
    nodes.pushBack(startNode_);
    for (int i = 0; i < candidates_.size(); ++i) {
        nodes.pushBack(candidates_[i].nodeId);
    }

    for (int i = 0; i < n; ++i) {
        timeMat_[i * n + i] = 0.0;
        distMat_[i * n + i] = 0.0;
        for (int j = 0; j < n; ++j) {
            if (i == j) continue;
            // 用出发时刻做一次静态预估矩阵（真正输出时刻表时会在 buildFullScheduleAndPath 里按动态时刻逐段重算）
            const RouteResult r = computeLeg(nodes[i], nodes[j], departClock_);
            if (r.found) {
                timeMat_[i * n + j] = r.seconds;
                distMat_[i * n + j] = r.distance;
            }
        }
    }
    return true;
}

bool ItineraryPlanner::evaluateOrder(const ArrayList<int>& order,
                                     double* outElapsed,
                                     double* outReward,
                                     int* outMandatory) const {
    const double deadline = departClock_ + budgetSeconds_;
    double curClock = departClock_;
    int curMat = 0;
    double reward = 0.0;
    int mand = 0;

    for (int i = 0; i < order.size(); ++i) {
        const int candIdx = order[i];
        if (candIdx < 0 || candIdx >= candidates_.size()) return false;
        const int nextMat = candIdx + 1;
        if (!isReachable(curMat, nextMat)) return false;

        const double travel = matTime(curMat, nextMat);
        const ItineraryCandidate& c = candidates_[candIdx];
        const double arrive = curClock + travel;
        if (arrive > c.closeClockSeconds + 1e-6) return false;

        const double startVisit = (arrive < c.openClockSeconds) ? c.openClockSeconds : arrive;
        const double depart = startVisit + c.staySeconds;
        if (depart > deadline + 1e-6) return false;

        curClock = depart;
        curMat = nextMat;
        reward += c.reward;
        if (c.mandatory) ++mand;
    }

    if (returnToStart_ && order.size() > 0) {
        if (!isReachable(curMat, 0)) return false;
        curClock += matTime(curMat, 0);
        if (curClock > deadline + 1e-6) return false;
    }

    if (outElapsed != nullptr) *outElapsed = curClock - departClock_;
    if (outReward != nullptr) *outReward = reward;
    if (outMandatory != nullptr) *outMandatory = mand;
    return true;
}

void ItineraryPlanner::dfs(int curMatIdx,
                           double curClock,
                           int depth,
                           int mandCnt,
                           double score) {
    ++explored_;
    if (explored_ >= nodeLimit_) {
        hitLimit_ = true;
        return;
    }

    const double deadline = departClock_ + budgetSeconds_;

    // 尝试以当前路径作为候选最优解
    bool canFinish = true;
    double endClock = curClock;
    if (returnToStart_ && depth > 0) {
        if (!isReachable(curMatIdx, 0)) {
            canFinish = false;
        } else {
            endClock = curClock + matTime(curMatIdx, 0);
            if (endClock > deadline + 1e-6) canFinish = false;
        }
    }

    if (canFinish && (depth > 0 || bestOrder_.empty())) {
        const double elapsed = endClock - departClock_;
        bool better = false;
        if (mandCnt > bestMand_) {
            better = true;
        } else if (mandCnt == bestMand_) {
            if (score > bestScore_ + 1e-6) {
                better = true;
            } else if (score >= bestScore_ - 1e-6 && elapsed < bestElapsed_ - 1e-6) {
                better = true;
            }
        }
        if (better) {
            bestMand_ = mandCnt;
            bestScore_ = score;
            bestElapsed_ = elapsed;
            bestOrder_ = curOrder_;
        }
    }

    const int k = candidates_.size();
    const int effectiveMax = (maxStops_ > 0 && maxStops_ < k) ? maxStops_ : k;
    if (depth >= effectiveMax) return;

    // 统计剩余可在时间窗和预算内独立到达的必访点数与最高可获分数上界
    int remMand = 0;
    double remScore = 0.0;
    int slotBudget = effectiveMax - depth;

    ArrayList<double> candUpperRewards;
    for (int i = 0; i < k; ++i) {
        if (used_[i]) continue;
        const int nextMat = i + 1;
        if (!isReachable(curMatIdx, nextMat)) continue;
        const ItineraryCandidate& c = candidates_[i];
        const double arrive = curClock + matTime(curMatIdx, nextMat);
        if (arrive > c.closeClockSeconds + 1e-6) continue;
        const double startVisit = (arrive < c.openClockSeconds) ? c.openClockSeconds : arrive;
        const double leave = startVisit + c.staySeconds;
        double retCost = 0.0;
        if (returnToStart_) {
            if (!isReachable(nextMat, 0)) continue;
            retCost = matTime(nextMat, 0);
        }
        if (leave + retCost > deadline + 1e-6) continue;

        if (c.mandatory) ++remMand;
        candUpperRewards.pushBack(c.reward);
    }

    // 必访覆盖数剪枝
    if (mandCnt + remMand < bestMand_) {
        ++pruned_;
        return;
    }

    // 插入排序（降序）取前 slotBudget 个候选得分作为紧上界（不使用 std::sort）
    for (int i = 1; i < candUpperRewards.size(); ++i) {
        const double key = candUpperRewards[i];
        int j = i - 1;
        while (j >= 0 && candUpperRewards[j] < key) {
            candUpperRewards[j + 1] = candUpperRewards[j];
            --j;
        }
        candUpperRewards[j + 1] = key;
    }
    const int take = (slotBudget < candUpperRewards.size()) ? slotBudget : candUpperRewards.size();
    for (int i = 0; i < take; ++i) remScore += candUpperRewards[i];

    // 若必访覆盖数最多只能追平当前最优，但得分上界仍低于当前最优，直接剪枝
    if (mandCnt + remMand == bestMand_ && score + remScore < bestScore_ - 1e-6) {
        ++pruned_;
        return;
    }

    // 分支扩展：优先尝试必访点，其次按单位距离收益启发排序以尽快抬高下界
    ArrayList<int> orderHint;
    ArrayList<double> hintPriority;
    for (int i = 0; i < k; ++i) {
        if (used_[i]) continue;
        const int nextMat = i + 1;
        if (!isReachable(curMatIdx, nextMat)) continue;
        const ItineraryCandidate& c = candidates_[i];
        const double travel = matTime(curMatIdx, nextMat);
        const double arrive = curClock + travel;
        if (arrive > c.closeClockSeconds + 1e-6) continue;
        const double startVisit = (arrive < c.openClockSeconds) ? c.openClockSeconds : arrive;
        const double leave = startVisit + c.staySeconds;
        double retCost = 0.0;
        if (returnToStart_) {
            if (!isReachable(nextMat, 0)) continue;
            retCost = matTime(nextMat, 0);
        }
        if (leave + retCost > deadline + 1e-6) continue;

        const double denom = (leave - curClock > 15.0) ? (leave - curClock) : 15.0;
        double pri = c.reward / denom;
        if (c.mandatory) pri += 10000.0;
        orderHint.pushBack(i);
        hintPriority.pushBack(pri);
    }

    // 对扩展顺序做插入排序（降序）
    for (int i = 1; i < orderHint.size(); ++i) {
        const int idxKey = orderHint[i];
        const double priKey = hintPriority[i];
        int j = i - 1;
        while (j >= 0 && hintPriority[j] < priKey) {
            orderHint[j + 1] = orderHint[j];
            hintPriority[j + 1] = hintPriority[j];
            --j;
        }
        orderHint[j + 1] = idxKey;
        hintPriority[j + 1] = priKey;
    }

    for (int h = 0; h < orderHint.size(); ++h) {
        if (hitLimit_) return;
        const int i = orderHint[h];
        const int nextMat = i + 1;
        const ItineraryCandidate& c = candidates_[i];
        const double arrive = curClock + matTime(curMatIdx, nextMat);
        const double startVisit = (arrive < c.openClockSeconds) ? c.openClockSeconds : arrive;
        const double leave = startVisit + c.staySeconds;

        used_[i] = 1;
        curOrder_.pushBack(i);
        dfs(nextMat, leave, depth + 1, mandCnt + (c.mandatory ? 1 : 0), score + c.reward);
        curOrder_.popBack();
        used_[i] = 0;
    }
}

ItineraryResult ItineraryPlanner::solveBranchAndBound() {
    ItineraryResult res;
    res.mandatoryTotal = mandatoryTotal_;
    if (matDim_ <= 0) return res;

    const auto t0 = std::chrono::steady_clock::now();

    curOrder_.clear();
    bestOrder_.clear();
    used_.resize(candidates_.size());
    used_.fill(0);
    bestMand_ = -1;
    bestScore_ = -1.0;
    bestElapsed_ = kInfCost;
    explored_ = 0;
    pruned_ = 0;
    hitLimit_ = false;

    dfs(0, departClock_, 0, 0, 0.0);

    const auto t1 = std::chrono::steady_clock::now();
    res.micros = std::chrono::duration<double, std::micro>(t1 - t0).count();
    res.explored = explored_;
    res.pruned = pruned_;
    res.optimal = !hitLimit_;

    if (bestOrder_.empty()) {
        res.ok = false;
        return res;
    }
    res.ok = buildFullScheduleAndPath(bestOrder_, &res);
    return res;
}

void ItineraryPlanner::greedyFill(ArrayList<int>& order,
                                  ArrayList<char>& used,
                                  bool mandatoryOnly,
                                  long long* explored,
                                  long long* pruned) const {
    const int k = candidates_.size();
    const int effectiveMax = (maxStops_ > 0 && maxStops_ < k) ? maxStops_ : k;

    double curElapsed = 0.0;
    double curReward = 0.0;
    int curMand = 0;
    evaluateOrder(order, &curElapsed, &curReward, &curMand);

    while (order.size() < effectiveMax) {
        int bestCand = -1;
        int bestPos = -1;
        double bestMetric = -1.0;
        double bestNewElapsed = kInfCost;

        for (int i = 0; i < k; ++i) {
            if (used[i]) continue;
            if (mandatoryOnly && !candidates_[i].mandatory) continue;

            for (int pos = 0; pos <= order.size(); ++pos) {
                ++(*explored);
                ArrayList<int> trial;
                trial.reserve(order.size() + 1);
                for (int p = 0; p < pos; ++p) trial.pushBack(order[p]);
                trial.pushBack(i);
                for (int p = pos; p < order.size(); ++p) trial.pushBack(order[p]);

                double newElapsed = 0.0;
                double newReward = 0.0;
                int newMand = 0;
                if (!evaluateOrder(trial, &newElapsed, &newReward, &newMand)) {
                    ++(*pruned);
                    continue;
                }

                const double deltaT = newElapsed - curElapsed;
                if (mandatoryOnly) {
                    // 必访点插入：优先选增量耗时最小的位置
                    if (bestCand < 0 || deltaT < bestNewElapsed - curElapsed - 1e-6) {
                        bestCand = i;
                        bestPos = pos;
                        bestNewElapsed = newElapsed;
                    }
                } else {
                    const double denom = (deltaT > 30.0) ? deltaT : 30.0;
                    const double ratio = candidates_[i].reward / denom;
                    if (ratio > bestMetric + 1e-9 ||
                        (ratio >= bestMetric - 1e-9 && newElapsed < bestNewElapsed - 1e-6)) {
                        bestMetric = ratio;
                        bestCand = i;
                        bestPos = pos;
                        bestNewElapsed = newElapsed;
                    }
                }
            }
        }

        if (bestCand < 0) break;

        ArrayList<int> next;
        next.reserve(order.size() + 1);
        for (int p = 0; p < bestPos; ++p) next.pushBack(order[p]);
        next.pushBack(bestCand);
        for (int p = bestPos; p < order.size(); ++p) next.pushBack(order[p]);
        order = next;
        used[bestCand] = 1;
        curElapsed = bestNewElapsed;
    }
}

ItineraryResult ItineraryPlanner::solveGreedyInsert2Opt() {
    ItineraryResult res;
    res.mandatoryTotal = mandatoryTotal_;
    if (matDim_ <= 0) return res;

    const auto t0 = std::chrono::steady_clock::now();
    long long explored = 0;
    long long pruned = 0;

    ArrayList<int> order;
    ArrayList<char> used;
    used.resize(candidates_.size());
    used.fill(0);

    // 阶段 1：优先插入所有必访点（含餐饮点）
    greedyFill(order, used, true, &explored, &pruned);

    // 阶段 2：按单位时间收益比填充其余高分点
    greedyFill(order, used, false, &explored, &pruned);

    // 阶段 3：非对称 2-opt 精修——每次反转子段后整体重估时间窗与耗时，禁止套对称增量公式
    bool improved = true;
    int guard = 0;
    while (improved && guard < 64) {
        improved = false;
        ++guard;
        double baseElapsed = 0.0;
        double baseReward = 0.0;
        int baseMand = 0;
        if (!evaluateOrder(order, &baseElapsed, &baseReward, &baseMand)) break;

        const int m = order.size();
        for (int i = 0; i < m - 1 && !improved; ++i) {
            for (int j = i + 1; j < m; ++j) {
                ++explored;
                ArrayList<int> trial = order;
                int l = i;
                int r = j;
                while (l < r) {
                    const int tmp = trial[l];
                    trial[l] = trial[r];
                    trial[r] = tmp;
                    ++l;
                    --r;
                }
                double newElapsed = 0.0;
                double newReward = 0.0;
                int newMand = 0;
                if (evaluateOrder(trial, &newElapsed, &newReward, &newMand)) {
                    if (newMand >= baseMand && newReward >= baseReward - 1e-6 &&
                        newElapsed < baseElapsed - 1e-3) {
                        order = trial;
                        improved = true;
                        break;
                    }
                } else {
                    ++pruned;
                }
            }
        }
    }

    // 阶段 4：利用 2-opt 省出的时间做一次补充插入
    greedyFill(order, used, false, &explored, &pruned);

    const auto t1 = std::chrono::steady_clock::now();
    res.micros = std::chrono::duration<double, std::micro>(t1 - t0).count();
    res.explored = explored;
    res.pruned = pruned;
    res.optimal = false;

    if (order.empty()) {
        res.ok = false;
        return res;
    }
    res.ok = buildFullScheduleAndPath(order, &res);
    return res;
}

bool ItineraryPlanner::buildFullScheduleAndPath(const ArrayList<int>& order,
                                                ItineraryResult* res) const {
    if (res == nullptr || graph_ == nullptr) return false;

    res->stops.clear();
    res->fullPath.clear();
    res->fullModes.clear();
    res->totalReward = 0.0;
    res->mandatoryCovered = 0;
    res->mandatoryTotal = mandatoryTotal_;
    res->totalTravelSeconds = 0.0;
    res->totalWaitSeconds = 0.0;
    res->totalStaySeconds = 0.0;
    res->totalElapsedSeconds = 0.0;
    res->totalDistance = 0.0;

    ItineraryStopSchedule startStop;
    startStop.candidateIndex = -1;
    startStop.nodeId = startNode_;
    startStop.arriveClockSeconds = departClock_;
    startStop.waitSeconds = 0.0;
    startStop.staySeconds = 0.0;
    startStop.departClockSeconds = departClock_;
    startStop.legDistance = 0.0;
    startStop.legTravelSeconds = 0.0;
    startStop.primaryMode = kModeWalk;
    res->stops.pushBack(startStop);
    res->fullPath.pushBack(startNode_);

    double curClock = departClock_;
    NodeId curNode = startNode_;

    auto appendLeg = [&](NodeId fromNode, NodeId toNode, double clockSec,
                         double* outDist, double* outSec, uint8_t* outMode) -> bool {
        const RouteResult leg = computeLeg(fromNode, toNode, clockSec);
        if (!leg.found) return false;
        *outDist = leg.distance;
        *outSec = leg.seconds;
        uint8_t modeSummary = kModeWalk;
        for (int m = 0; m < leg.modes.size(); ++m) {
            if (leg.modes[m] == kModeShuttle) {
                modeSummary = kModeShuttle;
                break;
            }
            if (leg.modes[m] == kModeBike) {
                modeSummary = kModeBike;
            }
        }
        *outMode = modeSummary;

        for (int j = 0; j < leg.path.size(); ++j) {
            if (!res->fullPath.empty() && res->fullPath.back() == leg.path[j]) continue;
            res->fullPath.pushBack(leg.path[j]);
        }
        for (int j = 0; j < leg.modes.size(); ++j) {
            res->fullModes.pushBack(leg.modes[j]);
        }
        return true;
    };

    for (int i = 0; i < order.size(); ++i) {
        const int candIdx = order[i];
        if (candIdx < 0 || candIdx >= candidates_.size()) return false;
        const ItineraryCandidate& c = candidates_[candIdx];

        double legDist = 0.0;
        double legSec = 0.0;
        uint8_t legMode = kModeWalk;
        if (!appendLeg(curNode, c.nodeId, curClock, &legDist, &legSec, &legMode)) {
            return false;
        }

        const double arrive = curClock + legSec;
        const double wait = (arrive < c.openClockSeconds) ? (c.openClockSeconds - arrive) : 0.0;
        const double depart = arrive + wait + c.staySeconds;

        ItineraryStopSchedule stop;
        stop.candidateIndex = candIdx;
        stop.nodeId = c.nodeId;
        stop.arriveClockSeconds = arrive;
        stop.waitSeconds = wait;
        stop.staySeconds = c.staySeconds;
        stop.departClockSeconds = depart;
        stop.legDistance = legDist;
        stop.legTravelSeconds = legSec;
        stop.primaryMode = legMode;
        stop.mandatory = c.mandatory;
        stop.isMeal = c.isMeal;
        res->stops.pushBack(stop);

        res->totalDistance += legDist;
        res->totalTravelSeconds += legSec;
        res->totalWaitSeconds += wait;
        res->totalStaySeconds += c.staySeconds;
        res->totalReward += c.reward;
        if (c.mandatory) ++res->mandatoryCovered;

        curNode = c.nodeId;
        curClock = depart;
    }

    if (returnToStart_ && order.size() > 0) {
        double legDist = 0.0;
        double legSec = 0.0;
        uint8_t legMode = kModeWalk;
        if (!appendLeg(curNode, startNode_, curClock, &legDist, &legSec, &legMode)) {
            return false;
        }
        ItineraryStopSchedule back;
        back.candidateIndex = -1;
        back.nodeId = startNode_;
        back.arriveClockSeconds = curClock + legSec;
        back.waitSeconds = 0.0;
        back.staySeconds = 0.0;
        back.departClockSeconds = back.arriveClockSeconds;
        back.legDistance = legDist;
        back.legTravelSeconds = legSec;
        back.primaryMode = legMode;
        res->stops.pushBack(back);

        res->totalDistance += legDist;
        res->totalTravelSeconds += legSec;
        curClock = back.arriveClockSeconds;
    }

    res->totalElapsedSeconds = curClock - departClock_;
    return res->fullPath.size() >= 2;
}

ItineraryResult ItineraryPlanner::solve(ItineraryAlgorithm algo) {
    if (algo == ItineraryAlgorithm::BranchAndBound) {
        return solveBranchAndBound();
    }
    return solveGreedyInsert2Opt();
}

}  // namespace ts
