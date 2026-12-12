// tests/test_core.cpp
// 单元测试：自研数据结构 / 最短路 / 分层图 / TSP 的正确性与边界条件
// 构建：cmake --build build --target ts_tests && ./ts_tests
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "core/landmark.h"
#include "core/multimodal.h"
#include "core/shortest_path.h"
#include "core/tsp.h"
#include "ds/array_list.h"
#include "ds/binary_heap.h"
#include "ds/directed_graph.h"
#include "services/route_service.h"
#include "services/user_service.h"
#include "storage/dataset.h"

using namespace ts;

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) {                                                       \
            ++g_pass;                                                     \
        } else {                                                          \
            ++g_fail;                                                     \
            std::printf("  [FAIL] %s:%d  %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                           \
    do {                                                                                \
        const double va = (a);                                                          \
        const double vb = (b);                                                          \
        if (std::fabs(va - vb) <= (eps)) {                                              \
            ++g_pass;                                                                   \
        } else {                                                                        \
            ++g_fail;                                                                   \
            std::printf("  [FAIL] %s:%d  %s=%.6f vs %s=%.6f\n", __FILE__, __LINE__, #a, \
                        va, #b, vb);                                                    \
        }                                                                               \
    } while (0)

namespace {

void testArrayList() {
    std::printf("[1] ArrayList\n");
    ArrayList<int> a;
    for (int i = 0; i < 1000; ++i) a.pushBack(i);
    CHECK(a.size() == 1000);
    CHECK(a[999] == 999);
    CHECK(a.capacity() >= 1000);

    ArrayList<int> b = a;  // 深拷贝
    b[0] = 42;
    CHECK(a[0] == 0);
    CHECK(b[0] == 42);

    ArrayList<int> c;
    c = std::move(b);
    CHECK(c.size() == 1000);
    CHECK(c[0] == 42);
    CHECK(b.size() == 0);  // NOLINT(bugprone-use-after-move)

    c.clear();
    CHECK(c.empty());
    c.pushBack(7);
    CHECK(c.size() == 1 && c[0] == 7);
}

void testHeap() {
    std::printf("[2] MinIndexHeap\n");
    MinIndexHeap heap(1200);
    std::mt19937 rng(12345);
    std::vector<double> keys(1000);
    for (int i = 0; i < 1000; ++i) {
        keys[i] = static_cast<double>(rng() % 100000);
        heap.insertOrDecrease(i, keys[i]);
    }
    CHECK(heap.size() == 1000);
    double last = -1.0;
    bool ascending = true;
    while (!heap.empty()) {
        const int id = heap.popMin();
        const double k = keys[id];
        if (k < last) ascending = false;
        last = k;
    }
    CHECK(ascending);
    CHECK(heap.empty());

    // decrease-key
    MinIndexHeap h2(10);
    for (int i = 0; i < 10; ++i) h2.insertOrDecrease(i, 100.0 - i);
    h2.decreaseKey(9, 1.0);
    CHECK(h2.minId() == 9);
    h2.decreaseKey(9, 2.0);  // 变大应被忽略
    CHECK_NEAR(h2.keyOf(9), 1.0, 1e-9);
}

void testGraphScale() {
    std::printf("[3] Dataset / Graph scale\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    CHECK(Dataset::buildSite(0, &g, &pois));
    CHECK(g.nodeCount() >= 100);
    CHECK(g.arcCount() >= 200);

    int buildings = 0;
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].kind != NodeKind::Facility) ++buildings;
    }
    CHECK(buildings >= 20);

    int facilityCount = 0;
    int catMask = 0;  // 用位图统计类别数（10 类）
    const char* cats[10] = {"商店", "饭店", "洗手间", "图书馆", "食堂",
                            "超市", "咖啡馆", "医务室", "快递站", "停车场"};
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].kind != NodeKind::Facility) continue;
        ++facilityCount;
        for (int c = 0; c < 10; ++c) {
            if (pois[i].category == cats[c]) catMask |= (1 << c);
        }
    }
    CHECK(facilityCount >= 50);
    int catCount = 0;
    for (int c = 0; c < 10; ++c) {
        if (catMask & (1 << c)) ++catCount;
    }
    CHECK(catCount >= 10);

    // 每个站点都可生成且规模达标
    bool allOk = true;
    for (int s = 0; s < Dataset::siteCount(); ++s) {
        DirectedGraph gg;
        ArrayList<PoiInfo> pp;
        if (!Dataset::buildSite(s, &gg, &pp)) {
            allOk = false;
            break;
        }
        if (gg.arcCount() < 200 || pp.size() < 70) {
            allOk = false;
            break;
        }
    }
    CHECK(allOk);
}

// 参考实现：Bellman-Ford（仅测试用）
std::vector<double> bellmanFord(const DirectedGraph& g, NodeId s, Metric metric,
                                uint8_t mask, double clock) {
    const int n = g.nodeCount();
    const double inf = 1e100;
    std::vector<double> d(static_cast<std::size_t>(n), inf);
    d[s] = 0.0;
    for (int iter = 0; iter < n - 1; ++iter) {
        bool changed = false;
        for (int u = 0; u < n; ++u) {
            if (d[u] >= inf) continue;
            for (int a = g.firstArc(u); a != -1; a = g.nextArc(a)) {
                const int v = g.arcTarget(a);
                double w = 0.0;
                if (metric == Metric::Distance) {
                    w = g.arcLength(a);
                } else {
                    const uint8_t m = g.arcMask(a) & mask;
                    if (m == 0) continue;
                    w = g.arcTime(a, m, TransportProfile{}, clock);
                }
                if (d[u] + w < d[v] - 1e-12) {
                    d[v] = d[u] + w;
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }
    return d;
}

void testDijkstra() {
    std::printf("[4] Dijkstra vs Bellman-Ford\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    Dataset::buildSite(7, &g, &pois);
    ShortestPathSolver solver(&g);
    TransportProfile prof;
    solver.setProfile(prof);

    std::mt19937 rng(999);
    bool ok = true;
    for (int t = 0; t < 40; ++t) {
        const int s = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        const int e = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        for (int mi = 0; mi < 2; ++mi) {
            const Metric metric = (mi == 0) ? Metric::Distance : Metric::Time;
            const double clock = 8 * 3600.0;
            const RouteResult r = solver.dijkstra(s, e, metric, kModeWalk | kModeBike, clock);
            const std::vector<double> ref = bellmanFord(g, s, metric, kModeWalk | kModeBike, clock);
            if (ref[e] >= 1e99) {
                if (r.found) ok = false;
            } else if (!r.found || std::fabs(r.cost - ref[e]) > 1e-6) {
                ok = false;
                std::printf("  mismatch s=%d e=%d metric=%d got=%.6f want=%.6f\n", s, e, mi,
                            r.cost, ref[e]);
            }
        }
    }
    CHECK(ok);
}

void testAstar() {
    std::printf("[5] A* == Dijkstra\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    Dataset::buildSite(3, &g, &pois);
    ShortestPathSolver solver(&g);
    std::mt19937 rng(2024);
    bool same = true;
    long long settledD = 0, settledA = 0;
    for (int t = 0; t < 60; ++t) {
        const int s = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        const int e = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        const Metric metric = (t % 2 == 0) ? Metric::Distance : Metric::Time;
        const RouteResult rd = solver.dijkstra(s, e, metric, kModeWalk, 9 * 3600.0);
        const RouteResult ra = solver.astar(s, e, metric, kModeWalk, 9 * 3600.0);
        if (rd.found != ra.found) same = false;
        if (rd.found && std::fabs(rd.cost - ra.cost) > 1e-6) same = false;
        settledD += rd.settled;
        settledA += ra.settled;
    }
    CHECK(same);
    std::printf("  settled: dijkstra=%lld astar=%lld\n", settledD, settledA);
    CHECK(settledA <= settledD);  // A* 不应扩展更多节点
}

void testLandmarkAstar() {
    std::printf("[5b] ALT landmark A*: admissibility & equality with Dijkstra\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    Dataset::buildSite(3, &g, &pois);

    LandmarkIndex index;
    const TransportProfile prof;
    CHECK(index.build(g, 8, prof, kModeWalk));
    CHECK(index.ready());
    CHECK(index.landmarkCount() >= 1);
    CHECK(index.nodeCount() == g.nodeCount());
    std::printf("  landmarks=%d build=%.1f us\n", index.landmarkCount(), index.buildMicros());

    ShortestPathSolver solver(&g);
    std::mt19937 rng(2024);
    bool same = true;
    bool admissible = true;
    long long settledA = 0, settledL = 0, settledD = 0;
    double lbSumD = 0.0, lbSumT = 0.0, costSumT = 0.0;
    int nT = 0;

    for (int t = 0; t < 80; ++t) {
        const int s = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        const int e = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        const Metric metric = (t % 2 == 0) ? Metric::Distance : Metric::Time;
        const RouteResult rd = solver.dijkstra(s, e, metric, kModeWalk, 9 * 3600.0);
        const RouteResult ra = solver.astar(s, e, metric, kModeWalk, 9 * 3600.0);
        const RouteResult rl =
            solver.astarLandmark(s, e, metric, kModeWalk, 9 * 3600.0, &index);

        if (rd.found != rl.found) same = false;
        if (rd.found && std::fabs(rd.cost - rl.cost) > 1e-6) same = false;
        settledD += rd.settled;
        settledA += ra.settled;
        settledL += rl.settled;

        // 可采纳性：下界不得超过真实最优代价（全图所有起点终点都要满足）
        for (NodeId v = 0; v < g.nodeCount(); ++v) {
            if (v == e) continue;
            const RouteResult rv = solver.dijkstra(v, e, metric, kModeWalk, 9 * 3600.0);
            if (!rv.found) continue;
            if (index.lowerBound(v, e, metric) > rv.cost + 1e-6) admissible = false;
        }

        if (metric == Metric::Time && rd.found) {
            lbSumT += index.lowerBound(s, e, metric);
            costSumT += rd.cost;
            ++nT;
        } else if (metric == Metric::Distance && rd.found) {
            lbSumD += index.lowerBound(s, e, metric);
        }
    }

    CHECK(same);
    CHECK(admissible);
    std::printf("  settled: dijkstra=%lld astar=%lld landmark=%lld\n", settledD, settledA,
                settledL);
    CHECK(settledL <= settledA);  // 地标启发更紧，出堆节点不应更多
    if (nT > 0 && costSumT > 0.0) {
        // 时间度量下地标下界应当有实际区分度（远高于 0）
        const double ratio = lbSumT / costSumT;
        std::printf("  time-metric lower bound / true cost = %.2f\n", ratio);
        CHECK(ratio > 0.50);  // 下界至少要达到真实代价的 50%，否则启发无意义
    }
    if (lbSumD > 0.0) {
        std::printf("  distance-metric lower bound total = %.1f m\n", lbSumD);
    }
}

void testAccountManagement() {
    std::printf("[12] Account management (password / delete)\n");
    UserService svc;
    int uidAlice = -1;
    int uidBob = -1;
    CHECK(svc.registerUser("alice", "pass1234", &uidAlice) == UserResult::Ok);
    CHECK(svc.registerUser("bob", "pass1234", &uidBob) == UserResult::Ok);

    // 口令下限统一为 6 位
    CHECK(svc.registerUser("shorty", "12345", nullptr) == UserResult::kInvalidInput);

    // 改密：旧口令必须正确，新口令必须够长
    CHECK(svc.changePassword(uidBob, "wrongpass", "newpass66") == UserResult::kBadCredentials);
    CHECK(svc.changePassword(uidBob, "pass1234", "123") == UserResult::kInvalidInput);
    CHECK(svc.changePassword(uidBob, "pass1234", "newpass66") == UserResult::Ok);
    CHECK(svc.changePassword(9999, "pass1234", "newpass66") == UserResult::kNotFound);

    int uid = -1;
    CHECK(svc.login("bob", "pass1234", &uid) == UserResult::kBadCredentials);
    CHECK(svc.login("bob", "newpass66", &uid) == UserResult::Ok && uid == uidBob);

    // 改密后换盐：同样口令再改一次，摘要也应不同
    const UserRecord* bobBefore = svc.findByUid(uidBob);
    CHECK(bobBefore != nullptr);
    const std::string oldSalt = bobBefore->salt;
    const std::string oldHash = bobBefore->passwordHash;
    CHECK(svc.changePassword(uidBob, "newpass66", "newpass66") == UserResult::Ok);
    const UserRecord* bobAfter = svc.findByUid(uidBob);
    CHECK(bobAfter != nullptr);
    CHECK(bobAfter->salt != oldSalt);
    CHECK(bobAfter->passwordHash != oldHash);
    CHECK(svc.login("bob", "newpass66", &uid) == UserResult::Ok);

    // 管理员强制重置（权限判断在 UI 层，服务层不校验调用者）
    CHECK(svc.resetPassword(uidBob, "reset999") == UserResult::Ok);
    CHECK(svc.login("bob", "newpass66", &uid) == UserResult::kBadCredentials);
    CHECK(svc.login("bob", "reset999", &uid) == UserResult::Ok);

    // 删除账号：索引必须重建，不能留下悬空槽位
    CHECK(svc.removeUser(9999) == false);
    CHECK(svc.removeUser(uidBob));
    CHECK(svc.userCount() == 1);
    CHECK(svc.findByName("bob") == nullptr);
    CHECK(svc.findByUid(uidBob) == nullptr);
    CHECK(svc.findByUid(uidAlice) != nullptr);
    CHECK(svc.login("alice", "pass1234", &uid) == UserResult::Ok && uid == uidAlice);
    // 删掉一个用户后仍可正常注册，且不能复用被删的 uid
    int uidCarol = -1;
    CHECK(svc.registerUser("carol", "pass1234", &uidCarol) == UserResult::Ok);
    CHECK(uidCarol != uidBob);

    // 最后一个管理员不能被删除
    CHECK(svc.isAdmin(uidAlice));
    CHECK(svc.removeUser(uidAlice) == false);
    CHECK(svc.userCount() == 2);

    // 改密后的盐/摘要必须能随 CSV 往返
    UserService reloaded;
    CHECK(reloaded.loadCsvLines(svc.toCsvLines()) == 2);
    CHECK(reloaded.login("alice", "pass1234", &uid) == UserResult::Ok);
    std::printf("  account ok: change/reset/remove + last-admin protection\n");
}

void testUserRoles() {
    std::printf("[11] User roles / permissions\n");
    UserService svc;
    int uidAlice = -1;
    int uidBob = -1;
    CHECK(svc.registerUser("alice", "pass1234", &uidAlice) == UserResult::Ok);
    CHECK(svc.registerUser("bob", "pass1234", &uidBob) == UserResult::Ok);

    // 首个注册用户自动成为管理员
    CHECK(svc.adminCount() == 1);
    CHECK(svc.isAdmin(uidAlice));
    CHECK(!svc.isAdmin(uidBob));

    // 提升 bob 为管理员后，允许降级 alice
    CHECK(svc.setRole(uidBob, UserRole::kAdmin));
    CHECK(svc.adminCount() == 2);
    CHECK(svc.setRole(uidAlice, UserRole::kUser));
    CHECK(!svc.isAdmin(uidAlice));

    // 最后一个管理员不能被降级，否则没人能管理系统
    CHECK(!svc.setRole(uidBob, UserRole::kUser));
    CHECK(svc.isAdmin(uidBob));
    CHECK(svc.adminCount() == 1);

    // 角色必须能持久化往返（CSV 第 8 列）
    const ArrayList<std::string> lines = svc.toCsvLines();
    UserService reloaded;
    CHECK(reloaded.loadCsvLines(lines) == 2);
    CHECK(reloaded.isAdmin(uidBob));
    CHECK(!reloaded.isAdmin(uidAlice));
    CHECK(reloaded.adminCount() == 1);

    // 旧格式（没有 role 列）载入后应自动补一个管理员
    ArrayList<std::string> legacy;
    legacy.pushBack("# uid,name,password_hash,salt,interest_tags,favorites,history");
    legacy.pushBack("7,olduser,deadbeef,salt1234,,,");
    UserService fromLegacy;
    CHECK(fromLegacy.loadCsvLines(legacy) == 1);
    CHECK(fromLegacy.adminCount() == 1);
    CHECK(fromLegacy.isAdmin(7));
    std::printf("  roles ok: admin persistence + last-admin protection\n");
}

void testMultimodal() {
    std::printf("[6] Multimodal layered graph\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    Dataset::buildSite(5, &g, &pois);
    TransportProfile prof;
    MultiModalSolver mm(&g);
    mm.setProfile(prof);
    mm.setFastMode(kModeShuttle);

    NodeId a = -1;
    NodeId b = -1;
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].kind == NodeKind::Attraction && a < 0) a = pois[i].nodeId;
        if (pois[i].kind == NodeKind::Facility && pois[i].category == "停车场" && b < 0) {
            b = pois[i].nodeId;
        }
    }
    CHECK(a >= 0 && b >= 0);
    const RouteResult r = mm.solve(a, b, 8 * 3600.0);
    CHECK(r.found);

    ShortestPathSolver sp(&g);
    const RouteResult walkOnly = sp.dijkstra(a, b, Metric::Time, kModeWalk, 8 * 3600.0);
    CHECK(walkOnly.found);
    // 混合交通不应比纯步行更慢（允许换乘惩罚带来的相等）
    CHECK(r.cost <= walkOnly.cost + 1e-6);
    std::printf("  multimodal=%.1fs walk=%.1fs\n", r.cost, walkOnly.cost);

    // 换乘惩罚极大时，应退化为纯步行
    TransportProfile heavy;
    heavy.modeSwitchPenalty = 1e7;
    MultiModalSolver mm2(&g);
    mm2.setProfile(heavy);
    mm2.setFastMode(kModeShuttle);
    const RouteResult r2 = mm2.solve(a, b, 8 * 3600.0);
    CHECK(r2.found);
    CHECK_NEAR(r2.cost, walkOnly.cost, 1e-3);

    // 路径合法性：每一段都必须支持所用通行方式，且 modes 长度严格等于 path.size() - 1
    CHECK(r.modes.size() == r.path.size() - 1);
    bool legsOk = true;
    int fastSegs = 0;
    for (int i = 0; i + 1 < r.path.size(); ++i) {
        bool found = false;
        const uint8_t need = (i < r.modes.size()) ? r.modes[i] : kModeWalk;
        if (need == kModeShuttle) ++fastSegs;
        for (int arc = g.firstArc(r.path[i]); arc != -1; arc = g.nextArc(arc)) {
            if (g.arcTarget(arc) == r.path[i + 1]) {
                if ((g.arcMask(arc) & need) != 0) found = true;
            }
        }
        if (!found) legsOk = false;
    }
    CHECK(legsOk);

    // 验证长距离行程确实产生快行段（修复此前 modes 恒退化为纯步行的 bug）
    int multiFastCount = 0;
    int fasterPairs = 0;
    for (int i = 0; i < pois.size() && i < 18; i += 3) {
        for (int j = i + 4; j < pois.size() && j < 24; j += 4) {
            const NodeId u = pois[i].nodeId;
            const NodeId v = pois[j].nodeId;
            const RouteResult rm = mm.solve(u, v, 10 * 3600.0);
            const RouteResult rw = sp.dijkstra(u, v, Metric::Time, kModeWalk, 10 * 3600.0);
            if (!rm.found || !rw.found) continue;
            CHECK(rm.modes.size() == rm.path.size() - 1);
            bool hasFast = false;
            for (int k = 0; k < rm.modes.size(); ++k) {
                if (rm.modes[k] == kModeShuttle) hasFast = true;
            }
            if (hasFast) ++multiFastCount;
            if (rm.cost + 5.0 < rw.cost) ++fasterPairs;
        }
    }
    std::printf("  fastSegs=%d  multimodalPairsWithShuttle=%d  fasterPairs=%d\n",
                fastSegs, multiFastCount, fasterPairs);
    CHECK(multiFastCount > 0);
    CHECK(fasterPairs > 0);

    // 校园站点（步行 + 自行车）也应正确输出 kModeBike 段并显著快于纯步行
    RouteService campusSvc;
    CHECK(campusSvc.selectSite(120));
    CHECK(campusSvc.fastMode() == kModeBike);
    int campusBikePairs = 0;
    const ArrayList<PoiInfo>& cPois = campusSvc.pois();
    for (int i = 0; i < cPois.size() && i < 16; i += 3) {
        const NodeId u = cPois[i].nodeId;
        const NodeId v = cPois[(i + 9) % cPois.size()].nodeId;
        const RouteResult rm = campusSvc.planMultimodal(u, v, 10 * 3600.0);
        const RouteResult rw =
            campusSvc.planSingle(u, v, Metric::Time, kModeWalk, 10 * 3600.0, RouterMode::Dijkstra);
        if (!rm.found || !rw.found) continue;
        bool hasBike = false;
        for (int k = 0; k < rm.modes.size(); ++k) {
            if (rm.modes[k] == kModeBike) hasBike = true;
        }
        if (hasBike && rm.cost + 5.0 < rw.cost) ++campusBikePairs;
    }
    CHECK(campusBikePairs > 0);
}

double tourCost(const ArrayList<double>& m, int n, const ArrayList<int>& order) {
    double c = 0.0;
    for (int i = 0; i + 1 < order.size(); ++i) c += m[order[i] * n + order[i + 1]];
    return c;
}

void testTsp() {
    std::printf("[7] TSP three algorithms\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    Dataset::buildSite(11, &g, &pois);

    for (int k = 3; k <= 8; ++k) {
        ArrayList<NodeId> points;
        for (int i = 0; i < pois.size() && points.size() < k + 1; i += 5) {
            points.pushBack(pois[i].nodeId);
        }
        TspPlanner planner(&g);
        planner.setMetric(Metric::Distance);
        planner.setModeMask(kModeWalk | kModeBike);
        planner.setClock(10 * 3600.0);
        CHECK(planner.buildMatrix(points));

        const TspResult bb = planner.solve(TspAlgorithm::BranchAndBound);
        const TspResult hk = planner.solve(TspAlgorithm::HeldKarp);
        const TspResult nn = planner.solve(TspAlgorithm::NearestNeighbor2Opt);
        CHECK(bb.route.size() == static_cast<std::size_t>(k + 2));
        CHECK(hk.route.size() == static_cast<std::size_t>(k + 2));
        CHECK(nn.route.size() == static_cast<std::size_t>(k + 2));
        CHECK_NEAR(bb.cost, hk.cost, 1e-6);   // 两个精确算法必须一致
        CHECK(nn.cost >= hk.cost - 1e-6);     // 启发式不得优于最优解
        std::printf("  k=%d  opt=%.2f  bnb=%.2f(%.2fms) hk=%.2f(%.2fms) 2opt=%.2f(%.2fms)\n", k,
                    hk.cost, bb.cost, bb.micros / 1000.0, hk.cost, hk.micros / 1000.0, nn.cost,
                    nn.micros / 1000.0);
    }
}

void testEdgeCases() {
    std::printf("[8] Edge cases\n");
    // 空图
    DirectedGraph empty;
    ShortestPathSolver spEmpty(&empty);
    const RouteResult r0 = spEmpty.dijkstra(0, 0, Metric::Distance, kModeWalk, 0.0);
    CHECK(!r0.found);

    // 单节点
    DirectedGraph one;
    one.addNode("only", 0, 0, NodeKind::Intersection);
    ShortestPathSolver spOne(&one);
    const RouteResult r1 = spOne.dijkstra(0, 0, Metric::Distance, kModeWalk, 0.0);
    CHECK(r1.found);
    CHECK_NEAR(r1.cost, 0.0, 1e-9);
    CHECK(r1.path.size() == 1);

    // 不连通
    DirectedGraph dis;
    const int a = dis.addNode("a", 0, 0, NodeKind::Intersection);
    const int b = dis.addNode("b", 10, 0, NodeKind::Intersection);
    const int c = dis.addNode("c", 20, 0, NodeKind::Intersection);
    dis.addEdge(a, b, 10.0, 1.4, kModeWalk, 1.0, 1.0, true);
    const RouteResult r2 = spEmpty.dijkstra(0, 0, Metric::Distance, kModeWalk, 0.0);
    CHECK(!r2.found);
    ShortestPathSolver spDis(&dis);
    const RouteResult r3 = spDis.dijkstra(a, c, Metric::Distance, kModeWalk, 0.0);
    CHECK(!r3.found);
    const RouteResult r4 = spDis.dijkstra(a, b, Metric::Distance, kModeWalk, 0.0);
    CHECK(r4.found && r4.path.size() == 2);

    // 非法索引
    const RouteResult r5 = spDis.dijkstra(-1, 999, Metric::Distance, kModeWalk, 0.0);
    CHECK(!r5.found);

    // 通行方式不匹配：仅电瓶车道路，步行不可达
    DirectedGraph shut;
    const int x = shut.addNode("x", 0, 0, NodeKind::Intersection);
    const int y = shut.addNode("y", 5, 0, NodeKind::Intersection);
    shut.addEdge(x, y, 5.0, 6.0, kModeShuttle, 1.0, 1.0, true);
    ShortestPathSolver spShut(&shut);
    CHECK(!spShut.dijkstra(x, y, Metric::Time, kModeWalk, 0.0).found);
    CHECK(spShut.dijkstra(x, y, Metric::Time, kModeShuttle, 0.0).found);

    // TSP：0 / 1 个目标
    TspPlanner planner(&dis);
    ArrayList<NodeId> pts1;
    pts1.pushBack(a);
    CHECK(!planner.buildMatrix(pts1));
}

void testCongestion() {
    std::printf("[9] Congestion model\n");
    DirectedGraph g;
    ArrayList<PoiInfo> pois;
    Dataset::buildSite(2, &g, &pois);
    ShortestPathSolver solver(&g);
    // 同一对点，高峰与凌晨的时间必须不同，且高峰更慢
    NodeId s = 0, t = g.nodeCount() - 1;
    const RouteResult night = solver.dijkstra(s, t, Metric::Time, kModeWalk, 3 * 3600.0);
    const RouteResult peak = solver.dijkstra(s, t, Metric::Time, kModeWalk, 8 * 3600.0);
    CHECK(night.found && peak.found);
    std::printf("  night=%.1fs peak=%.1fs\n", night.seconds, peak.seconds);
    CHECK(peak.seconds > night.seconds);

    bool sane = true;
    for (int e = 0; e < g.edgeCount(); ++e) {
        for (double h = 0; h < 24; h += 1.0) {
            const double c = g.congestion(e, h * 3600.0);
            if (c <= 0.0 || c > 1.0000001) sane = false;
        }
    }
    CHECK(sane);

    // 空间异质性：同一时刻不同道路的拥堵度必须有真实离散度，不能整齐划一
    auto checkSpread = [&](const DirectedGraph& gr, double hour) {
        double lo = 1.0, hi = 0.0;
        int smooth = 0, busy = 0;
        for (int e = 0; e < gr.edgeCount(); ++e) {
            const double c = gr.congestion(e, hour * 3600.0);
            if (c < lo) lo = c;
            if (c > hi) hi = c;
            if (c >= 0.76) ++smooth;
            if (c < 0.72) ++busy;
        }
        std::printf("  hour=%.1f congestion range=[%.2f, %.2f] smooth=%d busy=%d\n",
                    hour, lo, hi, smooth, busy);
        CHECK((hi - lo) >= 0.25);
        CHECK(smooth > 0 && busy > 0);
    };
    checkSpread(g, 8.0);
    checkSpread(g, 12.5);  // 午间核心热点仍有缓行/拥堵，外围与支路通畅

    // 合成常量边（cOff == cPeak）必须精确保持恒定，不引入伪波动
    DirectedGraph fixed;
    const int n0 = fixed.addNode("A", 0.0, 0.0, NodeKind::Intersection);
    const int n1 = fixed.addNode("B", 100.0, 0.0, NodeKind::Intersection);
    const EdgeId fe = fixed.addEdge(n0, n1, 100.0, 4.0, kModeWalk, 1.0, 1.0, true);
    CHECK_NEAR(fixed.congestion(fe, 8 * 3600.0), 1.0, 1e-9);
    CHECK_NEAR(fixed.congestion(fe, 18 * 3600.0), 1.0, 1e-9);
}

void testService() {
    std::printf("[10] RouteService\n");
    RouteService svc;
    CHECK(svc.selectSite(150));
    CHECK(svc.site().kind == SiteKind::Campus);
    CHECK(svc.fastMode() == kModeBike);
    CHECK(svc.pois().size() >= 70);

    const ArrayList<PoiInfo>& pois = svc.pois();
    ArrayList<NodeId> targets;
    for (int i = 0; i < 5 && i < pois.size(); ++i) targets.pushBack(pois[i].nodeId);
    const RoundTripPlan plan =
        svc.planRoundTrip(targets[0], targets, TspAlgorithm::HeldKarp, Metric::Distance, 10 * 3600.0);
    CHECK(plan.ok);
    CHECK(plan.tsp.route.size() == targets.size() + 1);
    CHECK(plan.path.size() >= 2);
    CHECK(plan.totalDistance > 0.0);

    // 混合交通多点回路：每段应记录实际通行方式，且至少包含快行段
    const RoundTripPlan mmPlan =
        svc.planRoundTrip(targets[0], targets, TspAlgorithm::HeldKarp, Metric::MultimodalTime,
                          10 * 3600.0);
    CHECK(mmPlan.ok);
    CHECK(mmPlan.modes.size() == mmPlan.path.size() - 1);
    bool mmHasFast = false;
    for (int i = 0; i < mmPlan.modes.size(); ++i) {
        if (mmPlan.modes[i] == svc.fastMode()) mmHasFast = true;
    }
    CHECK(mmHasFast);
}

}  // namespace

int main() {
    std::printf("=== travel_system core tests ===\n");
    testArrayList();
    testHeap();
    testGraphScale();
    testDijkstra();
    testAstar();
    testLandmarkAstar();
    testMultimodal();
    testTsp();
    testEdgeCases();
    testCongestion();
    testService();
    testUserRoles();
    testAccountManagement();

    std::printf("\n=== result: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
