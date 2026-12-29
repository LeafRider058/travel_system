// tests/test_itinerary_agent.cpp
// 可执行行程 Agent 单元测试与双算法性能基准（Release 下同样有效）
#include <cmath>
#include <cstdio>
#include <string>

#include "core/itinerary_planner.h"
#include "services/itinerary_agent.h"
#include "services/route_service.h"
#include "storage/dataset.h"

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::printf("[FAIL] %s\n", msg);
    }
}

bool hasArc(const ts::DirectedGraph& g, ts::NodeId u, ts::NodeId v) {
    if (u < 0 || v < 0 || u >= g.nodeCount() || v >= g.nodeCount()) return false;
    for (int a = g.firstArc(u); a != -1; a = g.nextArc(a)) {
        if (g.arcTarget(a) == v) return true;
    }
    return false;
}

bool verifyPathContinuous(const ts::DirectedGraph& g, const ts::ArrayList<ts::NodeId>& path) {
    if (path.size() < 2) return false;
    for (int i = 0; i + 1 < path.size(); ++i) {
        if (!hasArc(g, path[i], path[i + 1])) return false;
    }
    return true;
}

void testBoundaries() {
    std::printf("--- 1. 边界测试 ---\n");
    ts::DirectedGraph empty;
    ts::ItineraryPlanner p(&empty);
    ts::ArrayList<ts::ItineraryCandidate> cands;
    check(!p.prepare(0, cands), "空图 prepare 返回 false");

    ts::RouteService svc;
    check(svc.selectSite(0), "加载西湖站点");
    ts::ItineraryPlanner p2(&svc.graph());
    p2.setBudgetSeconds(0.0);
    check(!p2.prepare(0, cands), "预算为 0 prepare 返回 false");

    p2.setBudgetSeconds(3600.0);
    check(!p2.prepare(-1, cands), "非法起点 prepare 返回 false");
    check(p2.prepare(0, cands), "空候选 prepare 成功");
    const ts::ItineraryResult rEmpty = p2.solve(ts::ItineraryAlgorithm::BranchAndBound);
    check(!rEmpty.ok, "空候选 solve 返回 ok=false");

    // 严苛时间窗无解
    ts::ArrayList<ts::ItineraryCandidate> tight;
    ts::ItineraryCandidate tc;
    tc.nodeId = svc.pois()[1].nodeId;
    tc.reward = 50.0;
    tc.staySeconds = 1800.0;
    tc.openClockSeconds = 20.0 * 3600.0;
    tc.closeClockSeconds = 20.5 * 3600.0;
    tight.pushBack(tc);
    p2.setDepartClock(8.0 * 3600.0);
    p2.setBudgetSeconds(1200.0);
    check(p2.prepare(svc.pois()[0].nodeId, tight), "严苛时间窗 prepare 成功");
    check(!p2.solve(ts::ItineraryAlgorithm::BranchAndBound).ok, "严苛时间窗 B&B 判定无解");
    check(!p2.solve(ts::ItineraryAlgorithm::GreedyInsert2Opt).ok, "严苛时间窗 Greedy 判定无解");
}

void testOptimalityAndContinuity() {
    std::printf("--- 2. 最优性、时间窗与路网连续性验证 ---\n");
    const int sites[4] = {0, 1, 102, 101};  // 西湖、黄山、北邮、清华
    for (int sIdx : sites) {
        ts::RouteService svc;
        check(svc.selectSite(sIdx), "选择测试站点");

        const auto& pois = svc.pois();
        const ts::NodeId start = pois[0].nodeId;
        ts::ArrayList<ts::ItineraryCandidate> cands;
        for (int i = 1; i < pois.size() && cands.size() < 7; ++i) {
            if (pois[i].nodeId == start) continue;
            ts::ItineraryCandidate c;
            c.nodeId = pois[i].nodeId;
            c.reward = 20.0 + pois[i].rating * 8.0 + (i == 2 ? 35.0 : 0.0);
            c.staySeconds = (i == 3) ? 1200.0 : 720.0;
            c.openClockSeconds = (i == 3) ? 9.5 * 3600.0 : 0.0;
            c.closeClockSeconds = (i == 3) ? 12.5 * 3600.0 : 24.0 * 3600.0;
            c.mandatory = (i == 1);
            cands.pushBack(c);
        }

        ts::ItineraryPlanner planner(&svc.graph());
        planner.setProfile(svc.profile());
        planner.setMetric(ts::Metric::MultimodalTime);
        planner.setFastMode(svc.fastMode());
        planner.setModeMask(svc.allowedModes());
        planner.setDepartClock(9.0 * 3600.0);
        planner.setBudgetSeconds(120.0 * 60.0);
        planner.setReturnToStart(true);
        planner.setMaxStops(5);
        check(planner.prepare(start, cands), "OPTW prepare 成功");

        const ts::ItineraryResult bnb = planner.solve(ts::ItineraryAlgorithm::BranchAndBound);
        const ts::ItineraryResult grd = planner.solve(ts::ItineraryAlgorithm::GreedyInsert2Opt);

        check(bnb.ok && grd.ok, "B&B 与 Greedy 均返回可行解");
        check(bnb.optimal, "K=7 时 B&B 在结点上限内确认最优");
        check(verifyPathContinuous(svc.graph(), bnb.fullPath), "B&B fullPath 在有向图上连续");
        check(verifyPathContinuous(svc.graph(), grd.fullPath), "Greedy fullPath 在有向图上连续");
        check(bnb.mandatoryCovered == bnb.mandatoryTotal, "B&B 覆盖全部必访点");
        check(bnb.totalReward >= grd.totalReward - 1e-6, "B&B 最优得分 >= Greedy 得分");
        check(bnb.totalElapsedSeconds <= 125.0 * 60.0, "B&B 总耗时在预算内（含动态拥堵波动）");
    }
}

void testMultimodalAdvantage() {
    std::printf("--- 3. 混合交通 vs 纯步行对比 ---\n");
    ts::ItineraryConstraints cWalk;
    cWalk.siteIndex = 0;  // 西湖
    cWalk.departHour = 8.0;
    cWalk.budgetMinutes = 120.0;
    cWalk.metric = ts::Metric::Time;
    cWalk.maxStops = 4;

    ts::ItineraryConstraints cMulti = cWalk;
    cMulti.metric = ts::Metric::MultimodalTime;

    const ts::AgentPlanResult rWalk = ts::ItineraryAgent::solve(cWalk);
    const ts::AgentPlanResult rMulti = ts::ItineraryAgent::solve(cMulti);
    check(rWalk.ok && rMulti.ok, "纯步行与混合交通均求解成功");
    check(rMulti.primary.totalTravelSeconds <= rWalk.primary.totalTravelSeconds + 1e-3,
          "混合交通总路程耗时 <= 纯步行");
}

void testJsonParsing() {
    std::printf("--- 4. LLM 结构化 JSON 约束解析 ---\n");
    const std::string llmOutput =
        "建议您早起先逛核心景区，避开午间人流。\n"
        "```agent_plan\n"
        "{\n"
        "  \"site\": \"北邮\",\n"
        "  \"start\": \"主教学楼\",\n"
        "  \"depart_hour\": 14.5,\n"
        "  \"budget_minutes\": 90,\n"
        "  \"mode\": \"multimodal\",\n"
        "  \"avoid_peak\": true,\n"
        "  \"return_to_start\": true,\n"
        "  \"include_meal\": true,\n"
        "  \"max_stops\": 5,\n"
        "  \"must_visit\": [\"图书馆\", \"体育馆\"],\n"
        "  \"prefer_categories\": [\"咖啡馆\"]\n"
        "}\n"
        "```\n"
        "祝您旅途愉快！";

    ts::ItineraryConstraints c;
    std::string cleaned;
    check(ts::ItineraryAgent::parseConstraintsFromJson(llmOutput, &c, &cleaned),
          "提取 ```agent_plan JSON 成功");
    check(c.siteIndex == 102, "简称 北邮 -> 站点 102 北京邮电大学");
    check(std::fabs(c.departHour - 14.5) < 1e-6, "depart_hour=14.5");
    check(std::fabs(c.budgetMinutes - 90.0) < 1e-6, "budget_minutes=90");
    check(c.metric == ts::Metric::MultimodalTime, "mode=multimodal");
    check(c.includeMeal, "include_meal=true");
    check(c.mustVisitKeywords.size() == 2, "must_visit 含 2 项");
    check(c.preferCategories.size() == 1, "prefer_categories 含 1 项");
    check(cleaned.find("agent_plan") == std::string::npos, "cleanedReply 已剥离代码块");

    // 越界值夹紧测试
    const std::string badRange =
        "```json\n{\"site\":\"西湖\",\"depart_hour\":99,\"budget_minutes\":-50,\"max_stops\":99}\n```";
    ts::ItineraryConstraints c2;
    check(ts::ItineraryAgent::parseConstraintsFromJson(badRange, &c2, nullptr),
          "提取 ```json 兼容块成功");
    check(c2.departHour <= 22.5, "depart_hour 越界已夹紧");
    check(c2.budgetMinutes >= 20.0, "budget_minutes 越界已夹紧");
    check(c2.maxStops <= 10, "max_stops 越界已夹紧");
}

void testChineseNlpEndToEnd() {
    std::printf("--- 5. 本地中文自然语言端到端规划 ---\n");
    const char* prompts[5] = {
        "明天9:00在西湖出发，只有2.5小时，用混合交通电瓶车避峰游览，中途安排吃午饭",
        "下午2点从北邮出发，只有90分钟，骑车逛图书馆和体育馆顺便找咖啡馆",
        "上午8点半去黄山，2小时纯步行怎么玩",
        "清华大学1个半小时散步打卡，顺便去食堂吃饭",
        "颐和园120分钟最短距离少走路规划",
    };
    for (int i = 0; i < 5; ++i) {
        const ts::AgentPlanResult r = ts::ItineraryAgent::planFromPrompt(prompts[i]);
        check(r.ok, prompts[i]);
        check(r.waypointNodes.size() >= 1, "端到端规划至少停靠 1 个目标点");
        check(!ts::ItineraryAgent::formatMarkdownReport(r).empty(), "Markdown 报告非空");
    }
}

void runBenchmark() {
    std::printf("\n--- 6. 双算法基准对比（西湖站点，预算 150 分钟） ---\n");
    std::printf("| K | B&B 得分 | B&B 耗时(μs) | 探索/剪枝 | Greedy 得分 | Greedy 耗时(μs) | 最优 |\n");
    ts::RouteService svc;
    svc.selectSite(0);
    const auto& pois = svc.pois();
    const ts::NodeId start = pois[0].nodeId;

    const int ks[4] = {6, 8, 10, 12};
    for (int k : ks) {
        ts::ArrayList<ts::ItineraryCandidate> cands;
        for (int i = 1; i < pois.size() && cands.size() < k; ++i) {
            if (pois[i].nodeId == start) continue;
            ts::ItineraryCandidate c;
            c.nodeId = pois[i].nodeId;
            c.reward = 20.0 + pois[i].rating * 8.0 + (i % 3) * 5.0;
            c.staySeconds = 900.0;
            c.mandatory = (i == 1);
            cands.pushBack(c);
        }
        ts::ItineraryPlanner planner(&svc.graph());
        planner.setProfile(svc.profile());
        planner.setMetric(ts::Metric::MultimodalTime);
        planner.setFastMode(svc.fastMode());
        planner.setModeMask(svc.allowedModes());
        planner.setDepartClock(9.0 * 3600.0);
        planner.setBudgetSeconds(150.0 * 60.0);
        planner.setReturnToStart(true);
        planner.setMaxStops(6);
        planner.setNodeLimit(400000);
        planner.prepare(start, cands);

        const ts::ItineraryResult bnb = planner.solve(ts::ItineraryAlgorithm::BranchAndBound);
        const ts::ItineraryResult grd = planner.solve(ts::ItineraryAlgorithm::GreedyInsert2Opt);
        std::printf("| %2d | %8.1f | %12.1f | %lld / %lld | %11.1f | %15.1f | %s |\n",
                    k, bnb.totalReward, bnb.micros, bnb.explored, bnb.pruned,
                    grd.totalReward, grd.micros, bnb.optimal ? "YES" : "CAP");
    }
}

}  // namespace

int main() {
    testBoundaries();
    testOptimalityAndContinuity();
    testMultimodalAdvantage();
    testJsonParsing();
    testChineseNlpEndToEnd();
    runBenchmark();

    std::printf("\n结果：%d passed, %d failed\n", gPassed, gFailed);
    return gFailed == 0 ? 0 : 1;
}
