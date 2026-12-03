// tests/bench_routing.cpp
// 算法性能基准：输出 CSV 供报告画图
//   route_compare.csv   Dijkstra vs A*（不同站点规模 / 度量）
//   graph_scaling.csv   随机网格图规模扩展下的单点查询耗时
//   tsp_scaling.csv     三种 TSP 算法在不同目标数 k 下的耗时与路径质量
//   congestion.csv      一天内不同时刻的最短时间变化
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "core/multimodal.h"
#include "core/landmark.h"
#include "core/shortest_path.h"
#include "core/tsp.h"
#include "ds/directed_graph.h"
#include "services/route_service.h"
#include "storage/dataset.h"

using namespace ts;

namespace {

using Clock = std::chrono::steady_clock;

double microsSince(Clock::time_point t0) {
    return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   Clock::now() - t0)
                                   .count()) /
           1000.0;
}

void buildGridGraph(DirectedGraph* g, int rows, int cols, unsigned int seed) {
    std::mt19937 rng(seed);
    g->clear();
    std::vector<int> id(static_cast<std::size_t>(rows * cols), -1);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            char name[32];
            std::snprintf(name, sizeof(name), "N%d_%d", r, c);
            id[static_cast<std::size_t>(r * cols + c)] =
                g->addNode(name, c * 100.0, r * 100.0, NodeKind::Intersection);
        }
    }
    std::uniform_real_distribution<double> lenDist(80.0, 140.0);
    std::uniform_real_distribution<double> spdDist(1.3, 6.0);
    std::uniform_real_distribution<double> cDist(0.35, 1.0);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const int u = id[static_cast<std::size_t>(r * cols + c)];
            if (c + 1 < cols) {
                const int v = id[static_cast<std::size_t>(r * cols + c + 1)];
                g->addEdge(u, v, lenDist(rng), spdDist(rng), kModeWalk | kModeBike,
                           cDist(rng), cDist(rng) * 0.6, true);
            }
            if (r + 1 < rows) {
                const int v = id[static_cast<std::size_t>((r + 1) * cols + c)];
                g->addEdge(u, v, lenDist(rng), spdDist(rng), kModeWalk | kModeBike,
                           cDist(rng), cDist(rng) * 0.6, true);
            }
            if (r + 1 < rows && c + 1 < cols && ((r + c) % 3 == 0)) {
                const int v = id[static_cast<std::size_t>((r + 1) * cols + c + 1)];
                g->addEdge(u, v, lenDist(rng) * 1.2, spdDist(rng), kModeWalk,
                           cDist(rng), cDist(rng) * 0.7, true);
            }
        }
    }
}

void benchRouteCompare(const std::string& dir) {
    std::printf("\n== Dijkstra vs A* vs A*(ALT landmarks) ==\n");
    std::printf("%-14s %-10s %9s %9s %9s %8s %8s %8s %7s %7s\n", "site", "metric", "dij(us)",
                "astar(us)", "landmrk", "settlD", "settlA", "settlL", "sp-A*", "sp-ALT");
    std::string path = dir + "/route_compare.csv";
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "site,metric,samples,dijkstra_us,astar_us,landmark_us,"
                           "settled_dijkstra,settled_astar,settled_landmark,"
                           "speedup_astar,speedup_landmark,landmark_build_us\n");

    const int siteIds[] = {0, 40, 99, 120, 199};
    for (int si = 0; si < 5; ++si) {
        RouteService svc;
        if (!svc.selectSite(siteIds[si])) continue;
        const DirectedGraph& g = svc.graph();
        ShortestPathSolver solver(&g);
        std::mt19937 rng(4242u + static_cast<unsigned>(si));

        // 地标索引按掩码构建一次，查询阶段不再计入建表开销
        LandmarkIndex lmk;
        const uint8_t mask = kModeWalk | kModeBike;
        lmk.build(g, 8, svc.profile(), mask);

        for (int mi = 0; mi < 2; ++mi) {
            const Metric metric = (mi == 0) ? Metric::Distance : Metric::Time;
            const int samples = 300;
            double td = 0.0, ta = 0.0, tl = 0.0;
            long long sd = 0, sa = 0, sl = 0;
            for (int s = 0; s < samples; ++s) {
                const int a = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
                const int b = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
                if (a == b) continue;
                auto t0 = Clock::now();
                const RouteResult rd = solver.dijkstra(a, b, metric, kModeWalk | kModeBike, 8 * 3600.0);
                td += microsSince(t0);
                t0 = Clock::now();
                const RouteResult ra = solver.astar(a, b, metric, kModeWalk | kModeBike, 8 * 3600.0);
                ta += microsSince(t0);
                t0 = Clock::now();
                const RouteResult rl =
                    solver.astarLandmark(a, b, metric, kModeWalk | kModeBike, 8 * 3600.0, &lmk);
                tl += microsSince(t0);
                sd += rd.settled;
                sa += ra.settled;
                sl += rl.settled;
            }
            const double avgD = td / samples;
            const double avgA = ta / samples;
            const double avgL = tl / samples;
            std::printf("%-14s %-10s %9.2f %9.2f %9.2f %8lld %8lld %8lld %6.2fx %6.2fx\n",
                        svc.site().name.c_str(), metric == Metric::Distance ? "distance" : "time",
                        avgD, avgA, avgL, sd / samples, sa / samples, sl / samples,
                        avgA > 0 ? avgD / avgA : 0.0, avgL > 0 ? avgD / avgL : 0.0);
            if (f) {
                std::fprintf(f, "%s,%s,%d,%.3f,%.3f,%.3f,%lld,%lld,%lld,%.3f,%.3f,%.3f\n",
                             svc.site().name.c_str(),
                             metric == Metric::Distance ? "distance" : "time", samples, avgD, avgA,
                             avgL, sd / samples, sa / samples, sl / samples,
                             avgA > 0 ? avgD / avgA : 0.0, avgL > 0 ? avgD / avgL : 0.0,
                             lmk.buildMicros());
            }
        }
    }
    if (f) std::fclose(f);
    std::printf("  -> %s\n", path.c_str());
}

void benchGraphScaling(const std::string& dir) {
    std::printf("\n== graph scaling ==\n");
    std::printf("%8s %8s %10s %10s %8s\n", "nodes", "arcs", "dij(us)", "astar(us)", "speedup");
    std::string path = dir + "/graph_scaling.csv";
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "nodes,arcs,dijkstra_us,astar_us,speedup\n");

    const int sizes[] = {10, 20, 30, 40, 50, 70};
    for (int si = 0; si < 6; ++si) {
        const int n = sizes[si];
        DirectedGraph g;
        buildGridGraph(&g, n, n, 777u + static_cast<unsigned>(n));
        ShortestPathSolver solver(&g);
        std::mt19937 rng(31u + static_cast<unsigned>(n));
        const int samples = 100;
        double td = 0.0, ta = 0.0;
        for (int s = 0; s < samples; ++s) {
            const int a = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
            const int b = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
            auto t0 = Clock::now();
            solver.dijkstra(a, b, Metric::Distance, kModeWalk, 8 * 3600.0);
            td += microsSince(t0);
            t0 = Clock::now();
            solver.astar(a, b, Metric::Distance, kModeWalk, 8 * 3600.0);
            ta += microsSince(t0);
        }
        std::printf("%8d %8d %10.2f %10.2f %7.2fx\n", g.nodeCount(), g.arcCount(), td / samples,
                    ta / samples, ta > 0 ? td / ta : 0.0);
        if (f) {
            std::fprintf(f, "%d,%d,%.3f,%.3f,%.3f\n", g.nodeCount(), g.arcCount(), td / samples,
                         ta / samples, ta > 0 ? td / ta : 0.0);
        }
    }
    if (f) std::fclose(f);
    std::printf("  -> %s\n", path.c_str());
}

void benchTsp(const std::string& dir) {
    std::printf("\n== TSP scaling ==\n");
    std::printf("%3s %-22s %10s %12s %10s %8s\n", "k", "algorithm", "cost", "micros", "explored",
                "gap");
    std::string path = dir + "/tsp_scaling.csv";
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "k,algorithm,cost,micros,explored,optimal,gap_pct\n");

    RouteService svc;
    svc.selectSite(0);
    const DirectedGraph& g = svc.graph();
    const ArrayList<PoiInfo>& pois = svc.pois();

    for (int k = 5; k <= 13; k += 2) {
        ArrayList<NodeId> points;
        for (int i = 0; i < pois.size() && points.size() <= static_cast<std::size_t>(k); i += 4) {
            points.pushBack(pois[i].nodeId);
        }
        if (points.size() < static_cast<std::size_t>(k + 1)) continue;

        TspPlanner planner(&g);
        planner.setMetric(Metric::Distance);
        planner.setModeMask(kModeWalk | kModeBike);
        planner.setClock(9 * 3600.0);
        if (!planner.buildMatrix(points)) continue;

        const TspResult hk = planner.solve(TspAlgorithm::HeldKarp);
        const TspResult bb = planner.solve(TspAlgorithm::BranchAndBound);
        const TspResult nn = planner.solve(TspAlgorithm::NearestNeighbor2Opt);
        const double opt = hk.cost;

        const TspResult* all[3] = {&bb, &hk, &nn};
        for (int i = 0; i < 3; ++i) {
            const double gap = opt > 0 ? (all[i]->cost - opt) / opt * 100.0 : 0.0;
            std::printf("%3d %-22s %10.1f %12.1f %10lld %7.2f%%\n", k,
                        tspAlgorithmName(static_cast<TspAlgorithm>(i)), all[i]->cost,
                        all[i]->micros, all[i]->explored, gap);
            if (f) {
                std::fprintf(f, "%d,%s,%.3f,%.3f,%lld,%d,%.3f\n", k,
                             tspAlgorithmName(static_cast<TspAlgorithm>(i)), all[i]->cost,
                             all[i]->micros, all[i]->explored, all[i]->optimal ? 1 : 0, gap);
            }
        }
    }
    if (f) std::fclose(f);
    std::printf("  -> %s\n", path.c_str());
}

// 非对称有向随机图：用于暴露启发式算法在非度量实例上的差距
void buildAsymmetricGraph(DirectedGraph* g, int nodes, unsigned int seed) {
    std::mt19937 rng(seed);
    g->clear();
    for (int i = 0; i < nodes; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "V%d", i);
        g->addNode(name, (i % 10) * 100.0, (i / 10) * 100.0, NodeKind::Intersection);
    }
    std::uniform_real_distribution<double> w(50.0, 400.0);
    // 先构造一个大环保证强连通
    for (int i = 0; i < nodes; ++i) {
        g->addEdge(i, (i + 1) % nodes, w(rng), 2.0, kModeWalk, 1.0, 1.0, false);
    }
    // 再叠加单向随机弧（非对称，距离不满足三角不等式）
    for (int e = 0; e < nodes * 3; ++e) {
        const int u = static_cast<int>(rng() % static_cast<unsigned>(nodes));
        const int v = static_cast<int>(rng() % static_cast<unsigned>(nodes));
        if (u == v) continue;
        g->addEdge(u, v, w(rng) * 0.55, 2.0, kModeWalk, 1.0, 1.0, false);
    }
}

void benchTspAsymmetric(const std::string& dir) {
    std::printf("\n== TSP on asymmetric digraph (non-metric) ==\n");
    std::printf("%3s %-22s %10s %12s %10s %8s\n", "k", "algorithm", "cost", "micros", "explored",
                "gap");
    std::string path = dir + "/tsp_asymmetric.csv";
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "k,algorithm,cost,micros,explored,optimal,gap_pct\n");

    for (int k = 6; k <= 12; k += 2) {
        DirectedGraph g;
        buildAsymmetricGraph(&g, 60, 9001u + static_cast<unsigned>(k));
        std::mt19937 rng(55u + static_cast<unsigned>(k));
        ArrayList<NodeId> points;
        points.pushBack(0);
        while (points.size() <= static_cast<std::size_t>(k)) {
            const int v = static_cast<int>(rng() % 60u);
            bool dup = false;
            for (int i = 0; i < points.size(); ++i) {
                if (points[i] == v) dup = true;
            }
            if (!dup) points.pushBack(v);
        }
        TspPlanner planner(&g);
        planner.setMetric(Metric::Distance);
        planner.setModeMask(kModeWalk);
        planner.setClock(10 * 3600.0);
        if (!planner.buildMatrix(points)) continue;
        const TspResult hk = planner.solve(TspAlgorithm::HeldKarp);
        if (hk.cost >= 1e90) continue;
        const TspResult bb = planner.solve(TspAlgorithm::BranchAndBound);
        const TspResult nn = planner.solve(TspAlgorithm::NearestNeighbor2Opt);
        const TspResult* all[3] = {&bb, &hk, &nn};
        for (int i = 0; i < 3; ++i) {
            const double gap = hk.cost > 0 ? (all[i]->cost - hk.cost) / hk.cost * 100.0 : 0.0;
            std::printf("%3d %-22s %10.1f %12.1f %10lld %7.2f%%\n", k,
                        tspAlgorithmName(static_cast<TspAlgorithm>(i)), all[i]->cost,
                        all[i]->micros, all[i]->explored, gap);
            if (f) {
                std::fprintf(f, "%d,%s,%.3f,%.3f,%lld,%d,%.3f\n", k,
                             tspAlgorithmName(static_cast<TspAlgorithm>(i)), all[i]->cost,
                             all[i]->micros, all[i]->explored, all[i]->optimal ? 1 : 0, gap);
            }
        }
    }
    if (f) std::fclose(f);
    std::printf("  -> %s\n", path.c_str());
}

void benchCongestion(const std::string& dir) {
    std::printf("\n== congestion over the day ==\n");
    std::string path = dir + "/congestion.csv";
    std::FILE* f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "hour,peak_weight,walk_seconds,mixed_seconds,distance_m\n");

    RouteService svc;
    svc.selectSite(0);
    const DirectedGraph& g = svc.graph();
    ShortestPathSolver solver(&g);
    MultiModalSolver mm(&g);
    mm.setFastMode(kModeShuttle);

    const NodeId a = 0;
    const NodeId b = g.nodeCount() - 1;
    std::printf("%5s %8s %14s %14s\n", "hour", "weight", "walk(s)", "shuttle(s)");
    for (int h = 0; h <= 24; ++h) {
        const double clock = h * 3600.0;
        const RouteResult w = solver.dijkstra(a, b, Metric::Time, kModeWalk, clock);
        const RouteResult m = mm.solve(a, b, clock);
        const double weight = DirectedGraph::peakWeight(clock);
        std::printf("%5d %8.3f %14.1f %14.1f\n", h, weight, w.seconds, m.cost);
        if (f) {
            std::fprintf(f, "%d,%.4f,%.3f,%.3f,%.1f\n", h, weight, w.seconds, m.cost, w.distance);
        }
    }
    if (f) std::fclose(f);
    std::printf("  -> %s\n", path.c_str());
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = (argc > 1) ? argv[1] : "bench_out";
    std::printf("=== travel_system routing benchmarks (out: %s) ===\n", dir.c_str());
    benchRouteCompare(dir);
    benchGraphScaling(dir);
    benchTsp(dir);
    benchTspAsymmetric(dir);
    benchCongestion(dir);
    std::printf("\ndone.\n");
    return 0;
}
