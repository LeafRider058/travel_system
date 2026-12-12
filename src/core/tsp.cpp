// src/core/tsp.cpp
// 多点回路三算法实现：分支限界 / Held-Karp 状压 DP / 最近邻 + 2-opt
#include "core/tsp.h"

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

void TspPlanner::setGraph(const DirectedGraph* graph) {
    graph_ = graph;
    solver_.setGraph(graph);
}

bool TspPlanner::buildMatrix(const ArrayList<NodeId>& points) {
    if (graph_ == nullptr) return false;
    if (points.size() < 2) return false;
    const int m = points.size();
    points_ = points;
    matrix_.resize(m * m);
    legDist_.resize(m * m);
    solver_.setGraph(graph_);
    solver_.setProfile(profile_);

    ArrayList<double> d;
    ArrayList<int> prev;
    ArrayList<double> dd;
    if (metric_ == Metric::MultimodalTime) {
        MultiModalSolver mm(graph_);
        mm.setProfile(profile_);
        uint8_t fast = kModeBike;
        if ((modeMask_ & kModeShuttle) != 0) {
            fast = kModeShuttle;
        } else if ((modeMask_ & kModeBike) != 0) {
            fast = kModeBike;
        }
        mm.setFastMode(fast);
        for (int i = 0; i < m; ++i) {
            mm.singleSource(points[i], clockSeconds_, &d);
            solver_.singleSource(points[i], Metric::Distance, kModeWalk | fast, clockSeconds_, &dd,
                                 &prev);
            for (int j = 0; j < m; ++j) {
                matrix_[i * m + j] = d[points[j]];
                legDist_[i * m + j] = dd[points[j]];
            }
        }
    } else {
        for (int i = 0; i < m; ++i) {
            solver_.singleSource(points[i], metric_, modeMask_, clockSeconds_, &d, &prev);
            solver_.singleSource(points[i], Metric::Distance, modeMask_, clockSeconds_, &dd, &prev);
            for (int j = 0; j < m; ++j) {
                matrix_[i * m + j] = d[points[j]];
                legDist_[i * m + j] = dd[points[j]];
            }
        }
    }
    return true;
}

TspResult TspPlanner::solve(TspAlgorithm algo) {
    switch (algo) {
        case TspAlgorithm::BranchAndBound: return solveBranchAndBound();
        case TspAlgorithm::HeldKarp: return solveHeldKarp();
        case TspAlgorithm::NearestNeighbor2Opt: return solveNearestNeighbor2Opt();
    }
    return TspResult{};
}

// ---------------- 1) 回溯 + 分支限界 ----------------
double TspPlanner::lowerBound(int cur, int visitedCount) const {
    const int m = points_.size();
    double lb = 0.0;
    for (int j = 1; j < m; ++j) {
        if (visited_[j]) continue;
        double best = kInf;
        for (int x = 0; x < m; ++x) {
            if (x == j) continue;
            const bool usable = (x == 0) || (!visited_[x]);
            if (!usable) continue;
            const double c = matrix_[j * m + x];
            if (c < best) best = c;
        }
        if (best >= kInf) return kInf;
        lb += best;
    }
    (void)cur;
    (void)visitedCount;
    return lb;
}

void TspPlanner::dfs(int cur, int visitedCount, double cost) {
    ++explored_;
    if (explored_ > nodeLimit_) return;  // 超限截断（结果标记为非最优）
    const int m = points_.size();
    if (visitedCount == m) {
        const double total = cost + matrix_[cur * m + 0];
        if (total < bestCost_) {
            bestCost_ = total;
            bestOrder_ = stackOrder_;
        }
        return;
    }
    // 候选目标按当前边代价升序扩展（手写插入排序，n 很小）
    int candidates[64];
    double keys[64];
    int cn = 0;
    for (int j = 1; j < m && cn < 64; ++j) {
        if (visited_[j]) continue;
        candidates[cn] = j;
        keys[cn] = matrix_[cur * m + j];
        ++cn;
    }
    for (int i = 1; i < cn; ++i) {
        const int c = candidates[i];
        const double k = keys[i];
        int j = i - 1;
        while (j >= 0 && keys[j] > k) {
            candidates[j + 1] = candidates[j];
            keys[j + 1] = keys[j];
            --j;
        }
        candidates[j + 1] = c;
        keys[j + 1] = k;
    }

    for (int i = 0; i < cn; ++i) {
        const int j = candidates[i];
        const double step = matrix_[cur * m + j];
        if (step >= kInf) continue;
        const double nc = cost + step;
        if (nc >= bestCost_) {
            ++pruned_;
            continue;
        }
        visited_[j] = 1;
        stackOrder_.pushBack(j);
        const double lb = lowerBound(j, visitedCount + 1);
        if (nc + lb < bestCost_) {
            dfs(j, visitedCount + 1, nc);
        } else {
            ++pruned_;
        }
        stackOrder_.popBack();
        visited_[j] = 0;
    }
}

TspResult TspPlanner::solveBranchAndBound() {
    TspResult res;
    const int m = points_.size();
    if (m < 2) return res;
    const double t0 = nowMicros();

    // 初始上界：最近邻构造
    visited_.resize(m);
    visited_.fill(0);
    stackOrder_.clear();
    bestOrder_.clear();
    bestCost_ = 0.0;

    {
        int cur = 0;
        double c = 0.0;
        visited_[0] = 1;
        bestOrder_.pushBack(0);
        for (int step = 1; step < m; ++step) {
            int pick = -1;
            double best = kInf;
            for (int j = 1; j < m; ++j) {
                if (visited_[j]) continue;
                const double v = matrix_[cur * m + j];
                if (v < best) {
                    best = v;
                    pick = j;
                }
            }
            if (pick < 0) return res;
            c += best;
            cur = pick;
            visited_[pick] = 1;
            bestOrder_.pushBack(pick);
        }
        c += matrix_[cur * m + 0];
        bestCost_ = c;
    }

    visited_.fill(0);
    visited_[0] = 1;
    explored_ = 0;
    pruned_ = 0;
    stackOrder_.clear();
    stackOrder_.pushBack(0);
    dfs(0, 1, 0.0);

    res.cost = bestCost_;
    res.optimal = explored_ <= nodeLimit_;
    res.explored = explored_;
    res.pruned = pruned_;
    res.route.clear();
    for (int i = 0; i < bestOrder_.size(); ++i) {
        res.route.pushBack(points_[bestOrder_[i]]);
    }
    res.route.pushBack(points_[0]);
    res.micros = nowMicros() - t0;
    return res;
}

// ---------------- 2) Held-Karp 状压 DP ----------------
TspResult TspPlanner::solveHeldKarp() {
    TspResult res;
    const int m = points_.size();
    if (m < 2) return res;
    const int k = m - 1;  // 目标数
    if (k > 18) return res;  // 2^18 * 18 已是内存上限

    const double t0 = nowMicros();
    const int full = (1 << k) - 1;
    const long long states = static_cast<long long>(1 << k) * k;
    ArrayList<double> dp;
    dp.resize(static_cast<int>(states));
    dp.fill(kInf);
    ArrayList<int> parent;
    parent.resize(static_cast<int>(states));
    parent.fill(-1);

    for (int i = 0; i < k; ++i) {
        dp[(1 << i) * k + i] = matrix_[0 * m + (i + 1)];
    }

    for (int mask = 1; mask <= full; ++mask) {
        for (int last = 0; last < k; ++last) {
            if ((mask & (1 << last)) == 0) continue;
            const double base = dp[mask * k + last];
            if (base >= kInf) continue;
            for (int nxt = 0; nxt < k; ++nxt) {
                if (mask & (1 << nxt)) continue;
                const int nmask = mask | (1 << nxt);
                const double cand = base + matrix_[(last + 1) * m + (nxt + 1)];
                if (cand < dp[nmask * k + nxt]) {
                    dp[nmask * k + nxt] = cand;
                    parent[nmask * k + nxt] = last;
                }
            }
        }
    }

    double best = kInf;
    int lastBest = -1;
    for (int last = 0; last < k; ++last) {
        const double cand = dp[full * k + last] + matrix_[(last + 1) * m + 0];
        if (cand < best) {
            best = cand;
            lastBest = last;
        }
    }
    if (lastBest < 0) return res;

    ArrayList<int> order;
    int mask = full;
    int cur = lastBest;
    int guard = k + 2;
    while (cur >= 0 && guard-- > 0) {
        order.pushBack(cur + 1);
        const int prev = parent[mask * k + cur];
        mask ^= (1 << cur);
        cur = prev;
    }
    // order 目前为倒序（末 -> 首），反转后拼成闭环：起点 -> 各目标 -> 起点
    res.route.clear();
    res.route.pushBack(points_[0]);
    for (int i = order.size() - 1; i >= 0; --i) res.route.pushBack(points_[order[i]]);
    res.route.pushBack(points_[0]);

    res.cost = best;
    res.optimal = true;
    res.explored = static_cast<long long>(1 << k) * k * k;
    res.micros = nowMicros() - t0;
    return res;
}

// ---------------- 3) 最近邻 + 2-opt ----------------
TspResult TspPlanner::solveNearestNeighbor2Opt() {
    TspResult res;
    const int m = points_.size();
    if (m < 2) return res;
    const double t0 = nowMicros();

    // 最近邻构造
    ArrayList<char> used;
    used.resize(m);
    used.fill(0);
    ArrayList<int> route;
    route.pushBack(0);
    used[0] = 1;
    int cur = 0;
    for (int step = 1; step < m; ++step) {
        int pick = -1;
        double best = kInf;
        for (int j = 0; j < m; ++j) {
            if (used[j]) continue;
            const double v = matrix_[cur * m + j];
            if (v < best) {
                best = v;
                pick = j;
            }
        }
        if (pick < 0) return res;
        route.pushBack(pick);
        used[pick] = 1;
        cur = pick;
    }
    route.pushBack(0);

    auto cycleCost = [&](const ArrayList<int>& r) {
        double c = 0.0;
        for (int i = 0; i + 1 < r.size(); ++i) c += matrix_[r[i] * m + r[i + 1]];
        return c;
    };

    double bestCost = cycleCost(route);
    long long improves = 0;
    bool improved = true;
    int rounds = 0;
    while (improved && rounds < 200) {
        improved = false;
        ++rounds;
        // 固定起点（route[0]），对 1..m-1 段做 2-opt 反转
        for (int i = 1; i < m - 1; ++i) {
            for (int j = i + 1; j < m; ++j) {
                // 注意：经典 2-opt 的增量公式只在对称矩阵下成立。
                // 本系统的时间/距离矩阵可能非对称（单行道路、时间相关拥挤度），
                // 因此这里对反转后的整条回路重新求值，保证代价单调下降且始终是合法回路代价。
                int lo = i;
                int hi = j;
                while (lo < hi) {
                    const int tmp = route[lo];
                    route[lo] = route[hi];
                    route[hi] = tmp;
                    ++lo;
                    --hi;
                }
                const double trial = cycleCost(route);
                if (trial < bestCost - 1e-9) {
                    bestCost = trial;
                    improved = true;
                    ++improves;
                } else {
                    lo = i;
                    hi = j;
                    while (lo < hi) {
                        const int tmp = route[lo];
                        route[lo] = route[hi];
                        route[hi] = tmp;
                        ++lo;
                        --hi;
                    }
                }
            }
        }
    }

    res.route.clear();
    for (int i = 0; i < route.size(); ++i) res.route.pushBack(points_[route[i]]);
    res.cost = bestCost;
    res.optimal = false;
    res.explored = improves;
    res.micros = nowMicros() - t0;
    return res;
}

bool TspPlanner::expandRoute(const ArrayList<int>& order, ArrayList<NodeId>* outPath,
                             double* outCost) const {
    if (outPath == nullptr) return false;
    outPath->clear();
    if (order.size() < 2) return false;
    ShortestPathSolver local(graph_);
    local.setProfile(profile_);
    double total = 0.0;
    for (int i = 0; i + 1 < order.size(); ++i) {
        const RouteResult r = local.dijkstra(points_[order[i]], points_[order[i + 1]], metric_,
                                             modeMask_, clockSeconds_, true);
        if (!r.found) return false;
        total += r.cost;
        for (int j = 0; j < r.path.size(); ++j) {
            if (!outPath->empty() && outPath->back() == r.path[j]) continue;
            outPath->pushBack(r.path[j]);
        }
    }
    if (outCost) *outCost = total;
    return true;
}

}  // namespace ts
