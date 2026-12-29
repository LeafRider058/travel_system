// include/services/itinerary_agent.h
// 功能：可执行行程 Agent 编排层（LLM 结构化约束解析 / 本地确定性中文解析 + 本地 C++ 算法求解）。
//       将自然语言行程需求转换为 ItineraryConstraints，复用 RouteService 与 ItineraryPlanner
//       在真实/内置有向路网上求解无幻觉的精确时刻表、完整路径节点序列与双算法性能对比报告。
// 时间复杂度：意图解析 O(|prompt|)，候选筛选 O(|POI| log |POI|)，求解复用 ItineraryPlanner。
// 空间复杂度：O(|POI| + K^2 + V)
#pragma once

#include <string>

#include "common/types.h"
#include "core/itinerary_planner.h"
#include "ds/array_list.h"
#include "services/route_service.h"
#include "storage/dataset.h"

namespace ts {

struct ItineraryConstraints {
    std::string siteKeyword;
    int siteIndex = -1;
    std::string startKeyword;
    double departHour = 9.0;
    double budgetMinutes = 150.0;
    Metric metric = Metric::MultimodalTime;
    bool avoidPeak = true;
    bool returnToStart = true;
    bool includeMeal = false;
    double mealWindowStartHour = 11.5;
    double mealWindowEndHour = 13.5;
    int maxStops = 6;
    ArrayList<std::string> mustVisitKeywords;
    ArrayList<std::string> preferCategories;
    std::string parseSource = "Local-NLP";  // "LLM-JSON" 或 "Local-NLP"
};

struct AgentPlanResult {
    bool ok = false;
    std::string error;
    ItineraryConstraints constraints;
    SiteInfo site;
    NodeId startNode = kInvalidNode;
    ArrayList<NodeId> waypointNodes;        // 不含首尾起点的纯途经点顺序（供地图打针）
    ArrayList<std::string> stopNames;       // 与 primary.stops 一一对应
    ArrayList<std::string> stopCategories;  // 与 primary.stops 一一对应
    ItineraryResult primary;
    ItineraryResult bnbResult;
    ItineraryResult greedyResult;
    std::string chosenAlgorithmName;
};

class ItineraryAgent {
public:
    // 判断用户输入是否为行程规划请求
    static bool looksLikeItineraryRequest(const std::string& prompt);

    // 按关键词（支持 220 站点全名及常见高校/景区简称）解析站点编号，失败返回 -1
    static int resolveSiteIndex(const std::string& keyword);

    // 从 LLM 输出中提取 ```agent_plan ... ``` 或 ```json ... ``` 或内联 JSON 约束对象
    // 若 cleanedReply 非空，则移除提取到的代码围栏块后写入展示正文
    static bool parseConstraintsFromJson(const std::string& rawText,
                                         ItineraryConstraints* out,
                                         std::string* cleanedReply = nullptr);

    // 离线确定性中文自然语言约束解析（无 API Key 或 JSON 缺失时自动兜底）
    static ItineraryConstraints parseConstraintsFromPrompt(const std::string& prompt);

    // 根据约束在指定站点（独立 RouteService）上构建候选池并运行双算法对比求解
    static AgentPlanResult solve(const ItineraryConstraints& constraints);

    // 直接在外部已加载（或已完成高德真实路网提取）的 RouteService 上求解
    static AgentPlanResult solveOnService(const RouteService& service,
                                          const ItineraryConstraints& constraints);

    // 一站式端到端：本地中文解析 -> C++ 算法求解
    static AgentPlanResult planFromPrompt(const std::string& prompt);

    // 供 LLM System Prompt 注入的结构化 agent_plan JSON 协议说明
    static std::string buildAgentSchemaPromptHint();

    // 为目标站点构造真实存在地标清单摘要，供 LLM 参考（抑制地名幻觉）
    static std::string buildSiteLandmarkPromptHint(int siteIndex, int maxItems = 18);

    // 将求解结果格式化为带 HH:MM 精确时刻表与双算法实测对比的 Markdown 报告
    static std::string formatMarkdownReport(const AgentPlanResult& plan);
};

}  // namespace ts
