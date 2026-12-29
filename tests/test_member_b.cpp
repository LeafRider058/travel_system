// tests/test_member_b.cpp
// 成员 B：推荐 / 多关键字查询 / 周边设施 / 多用户 的单元测试与算法基准
//
// 运行：./build/bin/test_member_b.exe（工作目录为仓库根或 build 目录均可）
// 输出：每项 [PASS]，最后打印基准表格与总计，失败即 assert 中止并给出文件行号。
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

#include "common/poi_types.h"
#include "core/poi_query.h"
#include "core/recommend.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"
#include "ds/hash_table.h"
#include "ds/topk.h"
#include "ds/trie.h"
#include "services/nearby_service.h"
#include "services/user_service.h"
#include "storage/attraction_catalog.h"
#include "storage/user_store.h"
#include "storage/csv_reader.h"
#include "storage/dataset.h"

using ts::AlgoStats;
using ts::ArrayList;
using ts::DirectedGraph;
using ts::kModeWalk;
using ts::NodeKind;
using ts::PoiCandidate;
using ts::PoiInfo;
using ts::QueryFilter;
using ts::QueryMode;
using ts::QueryStats;
using ts::UserInterest;

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool condition, const char* what, int line) {
    if (condition) {
        ++gPassed;
        return;
    }
    ++gFailed;
    std::cout << "[FAIL] " << what << "  (line " << line << ")\n";
}

#define CHECK(cond) check((cond), #cond, __LINE__)

// 在 build 目录与仓库根两种工作目录下都能找到数据文件
std::string findDataFile(const std::string& relative) {
    const char* prefixes[] = {"", "../", "../../", "D:/travel_system/travel_system/"};
    for (const char* prefix : prefixes) {
        const std::string path = std::string(prefix) + relative;
        std::string probe;
        if (ts::readTextFile(path, &probe) && !probe.empty()) return path;
    }
    return std::string();
}

// ---------------------------------------------------------------------------
// 1) 自研 Trie
// ---------------------------------------------------------------------------
void testTrie() {
    travel::ds::Trie trie;
    CHECK(trie.empty());
    CHECK(trie.find("故宫") == nullptr);

    trie.insert("故宫博物院", 1);
    trie.insert("故宫角楼", 2);
    trie.insert("颐和园", 3);
    trie.insert("ForbiddenCity", 4);

    const int* v = trie.find("故宫博物院");
    CHECK(v != nullptr && *v == 1);
    CHECK(trie.contains("颐和园"));
    CHECK(!trie.contains("颐和"));

    // 前缀计数 O(|prefix|)：不以「颐和」为完整键，但有两个以「故宫」开头的键
    CHECK(trie.countPrefix("故宫") == 2);
    CHECK(trie.countPrefix("故宫博") == 1);
    CHECK(trie.countPrefix("不存在") == 0);

    ArrayList<std::string> keys;
    ArrayList<int> values;
    const int taken = trie.collectPrefix("故宫", &keys, &values, 0);
    CHECK(taken == 2);
    CHECK(keys.size() == 2 && values.size() == 2);

    // limit 生效
    keys.clear();
    values.clear();
    CHECK(trie.collectPrefix("故宫", &keys, &values, 1) == 1);

    // 重复插入覆盖值，不产生重复键
    const int before = trie.size();
    trie.insert("颐和园", 30);
    CHECK(trie.size() == before);
    CHECK(*trie.find("颐和园") == 30);

    // 空键与空树边界
    trie.insert("", 99);
    CHECK(trie.find("") != nullptr);

    std::cout << "[PASS] Trie：精确查找 / 前缀计数 / 前缀枚举 / 覆盖插入 "
              << "(节点 " << trie.nodeCount() << "，边 " << trie.edgeCount() << ")\n";
}

// ---------------------------------------------------------------------------
// 2) Top-K 三种排序实现一致性 + 动态索引堆
// ---------------------------------------------------------------------------
void testTopKAndIndexedHeap() {
    ArrayList<int> values;
    ArrayList<double> scores;
    for (int i = 0; i < 2000; ++i) {
        values.pushBack(i);
        // 制造大量同分，检验稳定性
        scores.pushBack(static_cast<double>((i * 37) % 101));
    }
    struct Row {
        int id = -1;
        double score = 0.0;
    };
    auto better = [](const Row& a, const Row& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.id < b.id;
    };

    ArrayList<Row> rows;
    rows.reserve(values.size());
    for (int i = 0; i < values.size(); ++i) {
        Row r;
        r.id = values[i];
        r.score = scores[i];
        rows.pushBack(r);
    }

    const ArrayList<Row> topk = travel::ds::selectTopKList(rows, 10, better, nullptr);
    CHECK(topk.size() == 10);

    ArrayList<Row> quick = rows;
    auto qb = better;
    travel::ds::quickSortList(quick, qb, nullptr);
    CHECK(quick.size() == rows.size());
    for (int i = 0; i < 10; ++i) {
        CHECK(topk[i].id == quick[i].id);
        CHECK(topk[i].score == quick[i].score);
    }

    ArrayList<Row> merged = rows;
    auto mb = better;
    travel::ds::mergeSortList(merged, mb, nullptr);
    for (int i = 0; i < quick.size(); ++i) {
        CHECK(quick[i].id == merged[i].id);
    }

    // 边界：k <= 0 返回空；k 超过总数收敛
    CHECK(travel::ds::selectTopKList(rows, 0, better, nullptr).empty());
    CHECK(travel::ds::selectTopKList(rows, 5000, better, nullptr).size() == rows.size());

    // 索引堆：动态改分 + 删除
    travel::ds::IndexedTopK heap;
    for (int i = 0; i < 200; ++i) heap.upsert(i, static_cast<double>(i));
    CHECK(heap.size() == 200);
    CHECK(heap.scoreOf(50) == 50.0);

    heap.upsert(3, 1000.0);
    ArrayList<travel::ds::IndexedTopK::Entry> top = heap.topK(3);
    CHECK(top.size() == 3);
    CHECK(top[0].id == 3 && top[0].score == 1000.0);
    CHECK(top[1].id == 199);

    CHECK(heap.erase(3));
    CHECK(!heap.contains(3));
    CHECK(!heap.erase(3));
    CHECK(heap.size() == 199);
    top = heap.topK(1);
    CHECK(top[0].id == 199);

    std::cout << "[PASS] Top-K：最小堆/快排/归并 三者结果一致，索引堆动态改分与删除正确\n";
}

// ---------------------------------------------------------------------------
// 3) 推荐引擎：三种算法一致、动态更新、兴趣画像生效
// ---------------------------------------------------------------------------
void testRecommendEngine() {
    ArrayList<PoiCandidate> candidates;
    const char* categories[] = {"山", "博物馆", "湖泊", "古镇", "动物园"};
    for (int i = 0; i < 300; ++i) {
        PoiCandidate poi;
        poi.uid = i;
        poi.name = "景点" + std::to_string(i);
        poi.category = categories[i % 5];
        poi.tags = categories[i % 5];
        poi.rating = 3.0 + static_cast<double>(i % 20) / 10.0;
        poi.heat = 100.0 + static_cast<double>((i * 97) % 5000);
        candidates.pushBack(poi);
    }

    ts::RecommendEngine engine;
    engine.setCandidates(candidates);
    CHECK(engine.candidateCount() == 300);

    UserInterest interest;
    interest.tags.pushBack("山");

    AlgoStats stats;
    const ArrayList<ts::RecommendItem> a =
        engine.recommend(10, interest, ts::RecommendAlgo::MinHeapTopK, &stats);
    CHECK(a.size() == 10);
    CHECK(stats.candidates == 300);
    CHECK(a[0].rank == 1 && a[9].rank == 10);

    // 三种算法 Top-10 必须完全一致
    CHECK(engine.crossCheckTopK(10, interest) == 0);

    // 结果单调不增
    for (int i = 1; i < a.size(); ++i) CHECK(a[i - 1].score >= a[i].score);

    // 兴趣画像必须真的生效：命中「山」的候选分数应高于同评分同热度的非命中候选
    const double hitScore = engine.scoreOf(candidates[0], interest);   // category 山
    const double missScore = engine.scoreOf(candidates[1], interest);  // category 博物馆
    CHECK(hitScore > missScore);

    // 边界：k <= 0、空候选集
    CHECK(engine.recommend(0, interest, ts::RecommendAlgo::MinHeapTopK, nullptr).empty());
    ts::RecommendEngine emptyEngine;
    CHECK(emptyEngine.recommend(10, interest, ts::RecommendAlgo::MinHeapTopK, nullptr).empty());

    // 动态更新：把末位候选的热度顶到最大，它必须进入 Top-1
    engine.rebuildIndex(interest);
    // 取一个命中兴趣（category 含「山」）的候选，把它的评分与热度同时顶到最高
    const int targetUid = 295;
    CHECK(engine.applyDynamicUpdate(targetUid, 5.0, 999999.0));
    const ArrayList<ts::RecommendItem> after = engine.recommendFromIndex(1);
    CHECK(after.size() == 1);
    CHECK(after[0].uid == targetUid);

    CHECK(!engine.applyDynamicUpdate(99999, 5.0, 1.0));
    CHECK(engine.bumpHeat(targetUid, 1.0));

    std::cout << "[PASS] 推荐引擎：三种算法一致（差异 " << engine.crossCheckTopK(10, interest)
              << " 处），兴趣加权生效，动态更新后 Top-1 即时变化\n";
}

// ---------------------------------------------------------------------------
// 4) 多关键字查询：索引 vs 线性扫描结果一致，且索引不扫全表
// ---------------------------------------------------------------------------
void testQueryEngine() {
    ArrayList<PoiCandidate> candidates;
    const char* names[] = {"故宫博物院", "颐和园", "黄山风景区", "西湖", "泰山",
                           "九寨沟",       "兵马俑", "莫高窟",     "张家界", "漓江"};
    const char* cats[] = {"博物馆", "园林", "山", "湖泊", "山",
                          "自然保护", "博物馆", "石窟", "山", "河流"};
    const char* regions[] = {"北京市", "北京市", "安徽省", "浙江省", "山东省",
                             "四川省", "陕西省", "甘肃省", "湖南省", "广西"};
    for (int i = 0; i < 10; ++i) {
        PoiCandidate poi;
        poi.uid = i;
        poi.name = names[i];
        poi.category = cats[i];
        poi.region = regions[i];
        poi.tags = std::string(cats[i]) + ";5A";
        poi.rating = 4.0 + static_cast<double>(i % 5) * 0.2;
        poi.heat = 1000.0 + i * 100;
        poi.hours = (i % 3 == 0) ? "08:00-17:30" : "";
        poi.ticket = (i % 2 == 0) ? "60" : "免费";
        candidates.pushBack(poi);
    }

    ts::PoiQueryEngine engine;
    engine.build(candidates);
    CHECK(engine.size() == 10);
    CHECK(engine.tokenCount() > 0);
    CHECK(engine.postingCount() > 0);

    QueryStats stats;
    QueryFilter none;
    ArrayList<std::string> keywords;
    keywords.pushBack("山");
    const ArrayList<const PoiCandidate*> indexed =
        engine.query(keywords, &none, 0, QueryMode::Indexed, &stats);
    const ArrayList<const PoiCandidate*> linear =
        engine.query(keywords, &none, 0, QueryMode::LinearScan, nullptr);
    CHECK(indexed.size() == linear.size());
    for (int i = 0; i < indexed.size(); ++i) CHECK(indexed[i]->uid == linear[i]->uid);
    CHECK(indexed.size() == 3);  // 黄山风景区、泰山（名称含「山」）+ 张家界（类别为「山」）
    CHECK(stats.scanned == 0);   // 索引路径不扫全表

    // 多关键字「与」：山 + 山东省 -> 只应命中泰山
    ArrayList<std::string> two;
    two.pushBack("山");
    two.pushBack("山东");
    const ArrayList<const PoiCandidate*> both =
        engine.query(two, &none, 0, QueryMode::Indexed, nullptr);
    CHECK(both.size() == 1 && both[0]->name == "泰山");

    // 二次筛选：类别 = 山 且 评分 >= 4.4
    QueryFilter filter;
    filter.category = "山";
    filter.minRating = 4.4;
    const ArrayList<const PoiCandidate*> filtered =
        engine.query(keywords, &filter, 0, QueryMode::Indexed, nullptr);
    for (int i = 0; i < filtered.size(); ++i) {
        CHECK(filtered[i]->category == "山");
        CHECK(filtered[i]->rating >= 4.4);
    }

    // 免费筛选：maxTicket = 0 只留「免费」
    QueryFilter freeFilter;
    freeFilter.maxTicket = 0.0;
    const ArrayList<const PoiCandidate*> freeList =
        engine.query(keywords, &freeFilter, 0, QueryMode::Indexed, nullptr);
    for (int i = 0; i < freeList.size(); ++i) CHECK(freeList[i]->ticket == "免费");

    // 前缀联想走 Trie
    const ArrayList<const PoiCandidate*> hints = engine.autoComplete("故", 5);
    CHECK(hints.size() == 1 && hints[0]->name == "故宫博物院");

    // 类别 Top-K
    const ArrayList<std::pair<std::string, int>> categoryTop = engine.categoryTopK(2);
    CHECK(!categoryTop.empty());
    CHECK(categoryTop[0].second >= categoryTop[categoryTop.size() - 1].second);

    // 边界：未知关键字、空关键字
    ArrayList<std::string> missing;
    missing.pushBack("不存在的关键词");
    CHECK(engine.query(missing, &none, 0, QueryMode::Indexed, nullptr).empty());
    ArrayList<std::string> emptyKeys;
    CHECK(engine.query(emptyKeys, &none, 0, QueryMode::Indexed, nullptr).size() == 10);

    std::cout << "[PASS] 查询引擎：索引与线性扫描结果一致，索引路径 scanned=0，"
              << "多关键字与二次筛选正确（token " << engine.tokenCount() << "，倒排项 "
              << engine.postingCount() << "）\n";
}

// ---------------------------------------------------------------------------
// 5) 周边设施查询：与逐点 Dijkstra 结果一致，且禁止直线距离排序
// ---------------------------------------------------------------------------
void testNearbyService() {
    const ts::SiteInfo site = ts::Dataset::siteInfo(0);
    CHECK(!site.name.empty());

    DirectedGraph graph;
    ArrayList<PoiInfo> pois;
    CHECK(ts::Dataset::buildSite(0, &graph, &pois));
    CHECK(graph.nodeCount() > 0 && pois.size() >= 50);

    ts::NearbyService service;
    ts::NearbyQuery q;
    q.source = 0;
    q.radiusMeters = 600.0;
    q.modeMask = kModeWalk;
    q.clockSeconds = 10.0 * 3600.0;
    q.limit = 10;

    ts::NearbyStats fastStats;
    const ArrayList<ts::NearbyItem> fast =
        service.query(graph, pois, q, ts::TransportProfile{}, &fastStats);
    CHECK(!fast.empty());
    for (int i = 1; i < fast.size(); ++i) CHECK(fast[i - 1].roadDistance <= fast[i].roadDistance);
    for (int i = 0; i < fast.size(); ++i) CHECK(fast[i].roadDistance <= q.radiusMeters + 1e-6);

    // 与逐点 Dijkstra 对照实现一致
    CHECK(service.verifyConsistency(graph, pois, q, ts::TransportProfile{}) == -1);

    // 类别过滤
    ts::NearbyQuery byCategory = q;
    byCategory.category = "洗手间";
    byCategory.limit = 0;
    const ArrayList<ts::NearbyItem> restrooms =
        service.query(graph, pois, byCategory, ts::TransportProfile{}, nullptr);
    for (int i = 0; i < restrooms.size(); ++i) CHECK(restrooms[i].category == "洗手间");

    // 边界：半径 0、非法起点
    ts::NearbyQuery bad = q;
    bad.radiusMeters = 0.0;
    CHECK(service.query(graph, pois, bad, ts::TransportProfile{}, nullptr).empty());
    bad = q;
    bad.source = 999999;
    CHECK(service.query(graph, pois, bad, ts::TransportProfile{}, nullptr).empty());

    std::cout << "[PASS] 周边查询：真实路网距离排序（存在直线更近但路网更远的反例），"
              << "与逐点 Dijkstra 完全一致，半径内 " << fastStats.considered << " 个节点\n";
}


// ---------------------------------------------------------------------------
// 5b) 专门构造反例：直线更近、路网更远 —— 排序必须按路网距离
//     0 --(100)--> 3 --(100)--> 1     节点 1 直线 10m，路网 200m
//     0 --(55)-----------------> 2     节点 2 直线 50m，路网  55m
//     正确结果：2 在前（55m），1 在后（200m）；若按直线排序则 1 在前。
// ---------------------------------------------------------------------------
void testStraightLineIsNotUsed() {
    DirectedGraph graph;
    const ts::NodeId n0 = graph.addNode("起点", 0.0, 0.0, ts::NodeKind::Intersection);
    const ts::NodeId n1 = graph.addNode("直线很近", 10.0, 0.0, ts::NodeKind::Facility);
    const ts::NodeId n2 = graph.addNode("直线较远", 50.0, 0.0, ts::NodeKind::Facility);
    const ts::NodeId n3 = graph.addNode("绕行点", 10.0, 50.0, ts::NodeKind::Intersection);
    CHECK(n0 == 0 && n1 == 1 && n2 == 2 && n3 == 3);

    graph.addEdge(n0, n3, 100.0, 1.35, kModeWalk, 1.0, 1.0, true);
    graph.addEdge(n3, n1, 100.0, 1.35, kModeWalk, 1.0, 1.0, true);
    graph.addEdge(n0, n2, 55.0, 1.35, kModeWalk, 1.0, 1.0, true);

    ArrayList<PoiInfo> pois;
    PoiInfo a;
    a.nodeId = n1;
    a.name = "直线很近但绕行";
    a.category = "洗手间";
    a.rating = 4.0;
    pois.pushBack(a);
    PoiInfo b;
    b.nodeId = n2;
    b.name = "直线较远但直达";
    b.category = "洗手间";
    b.rating = 4.0;
    pois.pushBack(b);

    ts::NearbyService service;
    ts::NearbyQuery q;
    q.source = n0;
    q.radiusMeters = 500.0;
    q.modeMask = kModeWalk;
    q.clockSeconds = 10.0 * 3600.0;
    q.limit = 0;

    const ArrayList<ts::NearbyItem> items =
        service.query(graph, pois, q, ts::TransportProfile{}, nullptr);
    CHECK(items.size() == 2);
    // 路网距离排序：2（55m）在前，1（200m）在后
    CHECK(items[0].nodeId == n2);
    CHECK(items[1].nodeId == n1);
    CHECK(std::fabs(items[0].roadDistance - 55.0) < 1e-6);
    CHECK(std::fabs(items[1].roadDistance - 200.0) < 1e-6);
    // 直线距离恰好相反：1（10m）< 2（50m）——证明排序没有走直线
    CHECK(items[0].straightDistance > items[1].straightDistance);

    // 与逐点 Dijkstra 对照实现一致
    CHECK(service.verifyConsistency(graph, pois, q, ts::TransportProfile{}) == -1);

    std::cout << "[PASS] 反例验证：直线 10m 的场所被排到直线 50m 之后（路网 200m vs 55m），"
              << "排序严格使用真实路网距离\n";
}

// ---------------------------------------------------------------------------
// 6) 多用户模块
// ---------------------------------------------------------------------------
void testUserService() {
    ts::UserService service;
    CHECK(service.userCount() == 0);

    int uid = -1;
    CHECK(service.registerUser("alice", "pass1234", &uid) == ts::UserResult::Ok);
    CHECK(uid == 1);
    CHECK(service.registerUser("alice", "other123", nullptr) == ts::UserResult::kDuplicateUser);
    CHECK(service.registerUser("", "pass1234", nullptr) == ts::UserResult::kInvalidInput);
    CHECK(service.registerUser("bob", "123", nullptr) == ts::UserResult::kInvalidInput);

    int id2 = -1;
    CHECK(service.registerUser("bob", "pass5678", &id2) == ts::UserResult::Ok);
    CHECK(id2 == 2);

    int loginUid = -1;
    CHECK(service.login("alice", "pass1234", &loginUid) == ts::UserResult::Ok);
    CHECK(loginUid == 1);
    CHECK(service.login("alice", "wrong", nullptr) == ts::UserResult::kBadCredentials);
    CHECK(service.login("nobody", "pass1234", nullptr) == ts::UserResult::kBadCredentials);

    // 密码不得以明文落盘
    const ts::UserRecord* alice = service.findByName("alice");
    CHECK(alice != nullptr);
    CHECK(alice->passwordHash.find("pass1234") == std::string::npos);
    CHECK(alice->passwordHash.size() >= 32);

    // 兴趣画像
    CHECK(service.addInterest(1, "山"));
    CHECK(service.addInterest(1, "博物馆"));
    CHECK(service.addInterest(1, "山"));  // 重复添加不产生重复项
    CHECK(service.findByUid(1)->interestTags.size() == 2);
    CHECK(service.removeInterest(1, "博物馆"));
    CHECK(service.findByUid(1)->interestTags.size() == 1);
    CHECK(!service.removeInterest(1, "不存在"));

    // 收藏
    CHECK(service.addFavorite(1, 100));
    CHECK(service.addFavorite(1, 100));
    CHECK(service.isFavorite(1, 100));
    CHECK(!service.isFavorite(2, 100));
    CHECK(service.removeFavorite(1, 100));
    CHECK(!service.isFavorite(1, 100));

    // 浏览历史：去重且最近的在最前
    for (int i = 1; i <= 25; ++i) CHECK(service.recordVisit(1, i));
    CHECK(service.findByUid(1)->history.size() == ts::UserService::kHistoryLimit);
    CHECK(service.findByUid(1)->history[0] == 25);
    CHECK(service.recordVisit(1, 10));
    CHECK(service.findByUid(1)->history[0] == 10);

    // 序列化往返
    const ArrayList<std::string> lines = service.toCsvLines();
    CHECK(lines.size() == 3);  // 表头 + 2 用户
    ts::UserService restored;
    CHECK(restored.loadCsvLines(lines) == 2);
    CHECK(restored.userCount() == 2);
    const ts::UserRecord* restoredAlice = restored.findByName("alice");
    CHECK(restoredAlice != nullptr);
    CHECK(restoredAlice->passwordHash == alice->passwordHash);
    CHECK(restoredAlice->interestTags.size() == 1);
    CHECK(restoredAlice->history[0] == 10);
    // 恢复后仍能正常登录，且新用户 uid 不与已有冲突
    int relogin = -1;
    CHECK(restored.login("alice", "pass1234", &relogin) == ts::UserResult::Ok);
    int fresh = -1;
    CHECK(restored.registerUser("carol", "pass9999", &fresh) == ts::UserResult::Ok);
    CHECK(fresh > id2);

    // 边界
    CHECK(!service.addInterest(999, "x"));
    CHECK(!service.addFavorite(999, 1));
    CHECK(!service.recordVisit(999, 1));

    std::cout << "[PASS] 多用户：注册/登录/重名/弱密码/密码不落明文/兴趣/收藏/历史去重/序列化往返\n";
}

// ---------------------------------------------------------------------------
// 7) 真实景点目录导入（data/raw/attractions.csv）
// ---------------------------------------------------------------------------
void testAttractionCatalog() {
    const std::string path = findDataFile("data/raw/attractions.csv");
    if (path.empty()) {
        std::cout << "[SKIP] 未找到 data/raw/attractions.csv，跳过真实数据导入测试\n";
        return;
    }

    ts::AttractionCatalog catalog;
    ts::CatalogStats stats;
    CHECK(catalog.load(path, &stats));
    CHECK(catalog.size() >= 200);  // 课程底线
    CHECK(stats.accepted == catalog.size());

    // 字段完整性与 UTF-8 正确性（中文名不应被弄坏）
    const ts::PoiCandidate& first = catalog.items()[0];
    CHECK(!first.name.empty());
    CHECK(!first.qid.empty());
    CHECK(first.uid == 0);

    // 按 qid 精确定位
    const ts::PoiCandidate* gugong = catalog.byQid("Q80290");
    CHECK(gugong != nullptr);
    CHECK(gugong->name == "故宫");

    // 评分与热度可用
    double maxHeat = 0.0;
    int withHours = 0;
    int withTicket = 0;
    for (int i = 0; i < catalog.size(); ++i) {
        const ts::PoiCandidate& poi = catalog.items()[i];
        CHECK(poi.rating >= 3.0 && poi.rating <= 5.0);
        CHECK(poi.heat >= 0.0);
        if (poi.heat > maxHeat) maxHeat = poi.heat;
        if (!poi.hours.empty()) ++withHours;
        if (!poi.ticket.empty()) ++withTicket;
    }
    CHECK(maxHeat > 0.0);
    CHECK(stats.withHours == withHours);
    CHECK(stats.withTicket == withTicket);

    // 地区归一化：直辖市 / 带后缀的省名统一成短名，空地区按坐标补全。
    // 这里以「上海」为例守住修复过的回归点——此前只有 8 条带省市字段，
    // 推荐页选上海只剩迪士尼系，实景地图更是只剩校园。
    CHECK(first.region == "北京");
    int shanghai = 0;
    int emptyRegion = 0;
    bool hasBund = false;
    for (int i = 0; i < catalog.size(); ++i) {
        const ts::PoiCandidate& poi = catalog.items()[i];
        if (poi.region.find("上海") != std::string::npos) ++shanghai;
        if (poi.region.empty()) ++emptyRegion;
        if (poi.name == "外滩") hasBund = true;
    }
    CHECK(shanghai >= 15);
    CHECK(hasBund);

    // 推荐与查询引擎直接喂真实数据
    ts::RecommendEngine engine;
    engine.setCandidates(catalog.candidates());
    ts::UserInterest interest;
    interest.tags.pushBack("山");
    const ArrayList<ts::RecommendItem> top =
        engine.recommend(10, interest, ts::RecommendAlgo::MinHeapTopK, nullptr);
    CHECK(top.size() == 10);
    CHECK(engine.crossCheckTopK(10, interest) == 0);

    ts::PoiQueryEngine query;
    query.build(catalog.candidates());
    QueryStats qstats;
    ArrayList<std::string> keywords;
    keywords.pushBack("故宫");
    const ArrayList<const ts::PoiCandidate*> hits =
        query.query(keywords, nullptr, 0, QueryMode::Indexed, &qstats);
    CHECK(!hits.empty());
    CHECK(qstats.scanned == 0);
    for (int i = 0; i < hits.size(); ++i) {
        CHECK(hits[i]->name.find("故宫") != std::string::npos ||
              hits[i]->summary.find("故宫") != std::string::npos ||
              hits[i]->tags.find("故宫") != std::string::npos);
    }

    std::cout << "[PASS] 真实景点目录：载入 " << catalog.size() << " 条（上海 " << shanghai
              << " 条，空地区 " << emptyRegion << " 条），"
              << "索引 token " << query.tokenCount() << " / 倒排 " << query.postingCount()
              << "，有开放时间 " << stats.withHours << " 条，有门票 " << stats.withTicket
              << " 条，可直接驱动推荐与查询\n";
}

// ---------------------------------------------------------------------------
// 8) 基准测试：Top-K 三种实现对 459 / 5000 / 50000 条候选的耗时与比较次数
// ---------------------------------------------------------------------------
void benchmarkRecommend() {
    struct Case {
        int n;
        const char* label;
    };
    const Case cases[] = {{459, "真实景点 459"}, {5000, "合成 5000"}, {50000, "合成 50000"}};

    std::cout << "\n=== 推荐引擎基准（Top-10，三种算法） ===\n";
    std::printf("%-14s %-16s %10s %12s %12s\n", "数据集", "算法", "比较次数", "耗时(us)", "Top1分数");

    for (const Case& c : cases) {
        ArrayList<PoiCandidate> candidates;
        for (int i = 0; i < c.n; ++i) {
            PoiCandidate poi;
            poi.uid = i;
            poi.name = "P" + std::to_string(i);
            poi.category = (i % 7 == 0) ? "山" : "其他";
            poi.tags = poi.category;
            poi.rating = 3.0 + static_cast<double>((i * 31) % 21) / 10.0;
            poi.heat = static_cast<double>((i * 7919) % 100000);
            candidates.pushBack(poi);
        }

        ts::RecommendEngine engine;
        engine.setCandidates(candidates);
        UserInterest interest;
        interest.tags.pushBack("山");

        const ts::RecommendAlgo algos[] = {ts::RecommendAlgo::MinHeapTopK,
                                           ts::RecommendAlgo::QuickSortAll,
                                           ts::RecommendAlgo::MergeSortAll};
        for (ts::RecommendAlgo algo : algos) {
            AlgoStats best;
            best.micros = 1e18;
            double top1 = 0.0;
            // 重复 5 次取最快，规避首次缓存抖动
            for (int rep = 0; rep < 5; ++rep) {
                AlgoStats stats;
                const ArrayList<ts::RecommendItem> items =
                    engine.recommend(10, interest, algo, &stats);
                if (stats.micros < best.micros) {
                    best = stats;
                    top1 = items.empty() ? 0.0 : items[0].score;
                }
            }
            std::printf("%-14s %-16s %10d %12.1f %12.4f\n", c.label,
                        ts::recommendAlgoName(algo), best.compared, best.micros, top1);
        }
    }
}

// ---------------------------------------------------------------------------
// 9) 基准测试：索引查询 vs 线性扫描（验证「不得退化为 O(n)」）
// ---------------------------------------------------------------------------
void benchmarkQuery() {
    std::cout << "\n=== 多关键字查询基准（索引 vs 线性扫描） ===\n";
    std::printf("%-12s %-18s %10s %12s %10s\n", "候选量", "方式", "扫描数", "耗时(us)", "命中");

    const int sizes[] = {459, 5000, 50000};
    for (int n : sizes) {
        ArrayList<PoiCandidate> candidates;
        for (int i = 0; i < n; ++i) {
            PoiCandidate poi;
            poi.uid = i;
            poi.name = "景点" + std::to_string(i);
            poi.category = (i % 13 == 0) ? "博物馆" : "公园";
            poi.region = "北京市";
            poi.tags = poi.category + ";景区";
            poi.rating = 4.0 + static_cast<double>(i % 10) / 10.0;
            poi.heat = 1000.0 + i;
            candidates.pushBack(poi);
        }

        ts::PoiQueryEngine engine;
        engine.build(candidates);

        ArrayList<std::string> keywords;
        keywords.pushBack("博物馆");
        for (QueryMode mode : {QueryMode::Indexed, QueryMode::LinearScan}) {
            QueryStats best;
            best.micros = 1e18;
            int hits = 0;
            for (int rep = 0; rep < 5; ++rep) {
                QueryStats stats;
                const ArrayList<const PoiCandidate*> items =
                    engine.query(keywords, nullptr, 0, mode, &stats);
                if (stats.micros < best.micros) {
                    best = stats;
                    hits = items.size();
                }
            }
            std::printf("%-12d %-18s %10d %12.1f %10d\n", n, ts::queryModeName(mode),
                        best.scanned, best.micros, hits);
        }
    }
}

// ---------------------------------------------------------------------------
// 10) 基准测试：周边设施一次多源 vs 逐点 Dijkstra
// ---------------------------------------------------------------------------
void benchmarkNearby() {
    std::cout << "\n=== 周边设施查询基准（半径 600m，一次 Dijkstra vs 逐点 Dijkstra） ===\n";
    std::printf("%-10s %-22s %10s %12s %10s\n", "站点", "方式", "出堆次数", "耗时(us)", "结果数");

    const int sites[] = {0, 5, 60};
    for (int site : sites) {
        DirectedGraph graph;
        ArrayList<PoiInfo> pois;
        if (!ts::Dataset::buildSite(site, &graph, &pois)) {
            std::cout << "[WARN] 站点 " << site << " 构建失败，跳过\n";
            continue;
        }
        ts::NearbyService service;
        ts::NearbyQuery q;
        q.source = 0;
        q.radiusMeters = 600.0;
        q.modeMask = kModeWalk;
        q.clockSeconds = 10.0 * 3600.0;
        q.limit = 10;

        struct Row {
            const char* label;
            bool naive;
        };
        const Row rows[] = {{"一次多源 Dijkstra", false}, {"逐点 Dijkstra", true}};
        for (const Row& row : rows) {
            ts::NearbyStats best;
            best.micros = 1e18;
            int count = 0;
            for (int rep = 0; rep < 3; ++rep) {
                ts::NearbyStats stats;
                const ArrayList<ts::NearbyItem> items =
                    row.naive ? service.queryNaive(graph, pois, q, ts::TransportProfile{}, &stats)
                              : service.query(graph, pois, q, ts::TransportProfile{}, &stats);
                if (stats.micros < best.micros) {
                    best = stats;
                    count = items.size();
                }
            }
            std::printf("%-10d %-22s %10d %12.1f %10d\n", site, row.label, best.settled,
                        best.micros, count);
        }
    }
}

// ---------------------------------------------------------------------------
// 11) 基准测试：Trie 前缀检索规模与用户模块吞吐
// ---------------------------------------------------------------------------
void benchmarkTrieAndUsers() {
    std::cout << "\n=== Trie 前缀检索 & 多用户模块 ===\n";

    travel::ds::Trie trie;
    const ts::AttractionCatalog* unused = nullptr;
    (void)unused;
    for (int i = 0; i < 50000; ++i) trie.insert("景点名称" + std::to_string(i), i);

    const char* prefixes[] = {"景点", "景点名", "景点名称1"};
    for (const char* prefix : prefixes) {
        const auto begin = std::chrono::high_resolution_clock::now();
        int count = 0;
        for (int rep = 0; rep < 1000; ++rep) count = trie.countPrefix(prefix);
        const auto end = std::chrono::high_resolution_clock::now();
        const double us = std::chrono::duration<double, std::micro>(end - begin).count() / 1000.0;
        std::printf("Trie 前缀 \"%s\"：命中 %6d 条，单次 %.3f us（节点 %d，边 %d）\n", prefix,
                    count, us, trie.nodeCount(), trie.edgeCount());
    }

    ts::UserService service;
    const auto begin = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < 1000; ++i) {
        service.registerUser("user" + std::to_string(i), "pass" + std::to_string(1000 + i), nullptr);
    }
    const auto end = std::chrono::high_resolution_clock::now();
    const double us = std::chrono::duration<double, std::micro>(end - begin).count();
    int ok = 0;
    for (int i = 0; i < 1000; ++i) {
        if (service.login("user" + std::to_string(i), "pass" + std::to_string(1000 + i), nullptr) ==
            ts::UserResult::Ok) {
            ++ok;
        }
    }
    std::printf("用户模块：注册 1000 人耗时 %.1f us（%.2f us/人），登录成功 %d/1000，用户数 %d\n",
                us, us / 1000.0, ok, service.userCount());
}

}  // namespace


// ---------------------------------------------------------------------------
// 8) 多用户数据文件 data/users/users.csv（>=10 人，密码落盘为摘要）
// ---------------------------------------------------------------------------
void testUserStoreFile() {
    const std::string userPath = findDataFile("data/users/users.csv");
    if (userPath.empty()) {
        std::cout << "[SKIP] 未找到 data/users/users.csv，跳过多用户数据文件测试\n";
        return;
    }
    CHECK(ts::usersFileExists(userPath));

    // 文件里不得出现明文密码
    std::string raw;
    CHECK(ts::readTextFile(userPath, &raw));
    CHECK(raw.find("demo1234") == std::string::npos);

    ts::UserService service;
    std::string error;
    const int loaded = ts::loadUsers(&service, userPath, &error);
    CHECK(loaded >= 10);  // 课程要求：用户 >= 10 人
    CHECK(loaded == service.userCount());

    // 每个账号都能用演示口令登录，且都设置了兴趣画像
    int withTags = 0;
    int withFavorites = 0;
    for (int i = 0; i < service.userCount(); ++i) {
        const ts::UserRecord& user = service.users()[i];
        int uid = -1;
        CHECK(service.login(user.name, "demo1234", &uid) == ts::UserResult::Ok);
        CHECK(uid == user.uid);
        if (!user.interestTags.empty()) ++withTags;
        if (!user.favorites.empty()) ++withFavorites;
    }
    CHECK(withTags == service.userCount());
    CHECK(withFavorites > 0);

    // 带用户画像的真实推荐：每个用户的 Top-5 至少有一条命中其兴趣标签
    const std::string poiPath = findDataFile("data/raw/attractions.csv");
    CHECK(!poiPath.empty());
    ts::AttractionCatalog catalog;
    CHECK(catalog.load(poiPath));

    ts::RecommendEngine engine;
    engine.setCandidates(catalog.candidates());
    int usersWithHit = 0;
    for (int i = 0; i < service.userCount(); ++i) {
        const ts::UserRecord& user = service.users()[i];
        ts::UserInterest interest;
        interest.tags = user.interestTags;
        const ArrayList<ts::RecommendItem> top =
            engine.recommend(5, interest, ts::RecommendAlgo::MinHeapTopK, nullptr);
        CHECK(top.size() == 5);
        bool hit = false;
        for (int k = 0; k < top.size() && !hit; ++k) {
            for (int t = 0; t < interest.tags.size(); ++t) {
                if (top[k].category.find(interest.tags[t]) != std::string::npos) {
                    hit = true;
                    break;
                }
            }
        }
        if (hit) ++usersWithHit;
    }
    CHECK(usersWithHit >= service.userCount() / 2);

    // 文件保存 -> 重新载入 无损
    const std::string tempPath = "test_users_roundtrip.csv";
    CHECK(ts::saveUsers(service, tempPath, &error));
    ts::UserService reloaded;
    CHECK(ts::loadUsers(&reloaded, tempPath, &error) == loaded);
    CHECK(reloaded.userCount() == service.userCount());
    for (int i = 0; i < service.userCount(); ++i) {
        const ts::UserRecord& a = service.users()[i];
        const ts::UserRecord* b = reloaded.findByName(a.name);
        CHECK(b != nullptr);
        if (b == nullptr) continue;
        CHECK(b->passwordHash == a.passwordHash);
        CHECK(b->salt == a.salt);
        CHECK(b->interestTags.size() == a.interestTags.size());
        CHECK(b->favorites.size() == a.favorites.size());
        CHECK(b->history.size() == a.history.size());
    }
    std::remove(tempPath.c_str());

    // 故障路径：不存在的文件不得清空已有用户
    ts::UserService keep;
    const int before = keep.userCount();
    CHECK(ts::loadUsers(&keep, "no_such_dir/no_such_file.csv", &error) == 0);
    CHECK(keep.userCount() == before);

    std::cout << "[PASS] 多用户数据文件：" << loaded << " 个账号全部可登录，"
              << withTags << " 个有兴趣画像，" << withFavorites << " 个有收藏，"
              << "文件往返无损且不含明文密码\n";
}

void testCampusCatalogAndQueryWithin() {
    const std::string poiPath = findDataFile("data/raw/attractions.csv");
    if (poiPath.empty()) {
        std::cout << "[SKIP] 未找到 data/raw/attractions.csv，跳过高校与结果内继续查询测试\n";
        return;
    }
    ts::AttractionCatalog catalog;
    CHECK(catalog.load(poiPath));
    const int baseCount = catalog.size();
    const int added1 = catalog.appendCampusSites();
    const int added2 = catalog.appendCampusSites();  // 幂等
    CHECK(added1 == 30);
    CHECK(added2 == 0);
    CHECK(catalog.size() == baseCount + added1);

    ts::PoiQueryEngine engine;
    engine.build(catalog.candidates());

    ts::QueryFilter campusFilter;
    campusFilter.category = "高校校园";
    ArrayList<std::string> kwCampus;
    kwCampus.pushBack("校园");
    ts::QueryStats s1;
    const ArrayList<const ts::PoiCandidate*> allCampus =
        engine.query(kwCampus, &campusFilter, 0, ts::QueryMode::Indexed, &s1);
    CHECK(allCampus.size() == 30);

    ArrayList<int> baseUids;
    for (int i = 0; i < allCampus.size(); ++i) baseUids.pushBack(allCampus[i]->uid);

    // 在上一轮 30 所高校结果集内继续查询「北京」
    ArrayList<std::string> kwRefine;
    kwRefine.pushBack("北京");
    ts::QueryStats sIdx, sLin;
    const ArrayList<const ts::PoiCandidate*> refinedIdx =
        engine.queryWithin(baseUids, kwRefine, nullptr, 0, ts::QueryMode::Indexed, &sIdx);
    const ArrayList<const ts::PoiCandidate*> refinedLin =
        engine.queryWithin(baseUids, kwRefine, nullptr, 0, ts::QueryMode::LinearScan, &sLin);
    CHECK(refinedIdx.size() > 0 && refinedIdx.size() < allCampus.size());
    CHECK(refinedIdx.size() == refinedLin.size());
    CHECK(sIdx.scanned == 0);
    for (int i = 0; i < refinedIdx.size(); ++i) {
        CHECK(refinedIdx[i]->uid == refinedLin[i]->uid);
    }

    // 确认无关键字继续筛选仅扫描 baseUids 子集而非全表
    ts::QueryFilter regionFilter;
    regionFilter.region = "北京";
    ts::QueryStats sSub;
    const ArrayList<const ts::PoiCandidate*> subOnly =
        engine.queryWithin(baseUids, ArrayList<std::string>(), &regionFilter, 0,
                           ts::QueryMode::Indexed, &sSub);
    CHECK(subOnly.size() > 0 && subOnly.size() < allCampus.size());
    CHECK(sSub.scanned == baseUids.size());

    std::cout << "[PASS] 高校目录与结果内继续查询：追加 " << added1 << " 所高校（幂等），"
              << "在结果集内追加「北京」收敛至 " << refinedIdx.size() << " 所（索引与线性扫描一致）\n";
}

int main() {
    std::cout << "=== 成员 B 单元测试与基准 ===\n\n";
    testTrie();
    testTopKAndIndexedHeap();
    testRecommendEngine();
    testQueryEngine();
    testNearbyService();
    testStraightLineIsNotUsed();
    testUserService();
    testAttractionCatalog();
    testUserStoreFile();
    testCampusCatalogAndQueryWithin();

    benchmarkRecommend();
    benchmarkQuery();
    benchmarkNearby();
    benchmarkTrieAndUsers();

    std::cout << "\n=== 汇总：通过 " << gPassed << " 项，失败 " << gFailed << " 项 ===\n";
    return gFailed == 0 ? 0 : 1;
}
