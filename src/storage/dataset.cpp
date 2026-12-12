// src/storage/dataset.cpp
// 程序化路网生成器：固定种子 => 完全可复现，用于演示、单元测试与 Benchmark
#include "storage/dataset.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace ts {

namespace {

struct Rng {
    unsigned int s;
    explicit Rng(unsigned int seed) : s(seed == 0u ? 1u : seed) {}
    unsigned int next() {
        s = s * 1664525u + 1013904223u;
        return s;
    }
    double uni() { return static_cast<double>(next() >> 8) / 16777216.0; }
    int range(int n) { return n <= 0 ? 0 : static_cast<int>(uni() * n); }
    double between(double a, double b) { return a + (b - a) * uni(); }
};

// 景区站点：名称与所在城市成对出现。
// 主表 30 条保持原有编号（0..29），额外表补齐上海、南京等只有校园、没有景区的城市，
// 避免「实景地图里选上海只剩校园」这类地区内容单一的问题。
struct ScenicSpot {
    const char* name;
    const char* region;
};
const ScenicSpot kScenicMain[] = {
    {"西湖", "杭州"},       {"黄山", "黄山"},         {"颐和园", "北京"},
    {"泰山", "泰安"},       {"张家界", "张家界"},     {"九寨沟", "阿坝"},
    {"丽江古城", "丽江"},   {"鼓浪屿", "厦门"},       {"长白山", "延边"},
    {"婺源", "上饶"},       {"峨眉山", "乐山"},       {"华山", "渭南"},
    {"千岛湖", "杭州"},     {"武夷山", "南平"},       {"普陀山", "舟山"},
    {"云台山", "焦作"},     {"喀纳斯", "阿勒泰"},     {"莫高窟", "敦煌"},
    {"平遥古城", "晋中"},   {"乌镇", "嘉兴"},         {"周庄", "苏州"},
    {"泸沽湖", "丽江"},     {"玉龙雪山", "丽江"},     {"香格里拉", "迪庆"},
    {"神农架", "神农架"},   {"雁荡山", "温州"},       {"天山天池", "昌吉"},
    {"青海湖", "海北"},     {"黄果树", "安顺"},       {"桂林漓江", "桂林"},
};
const ScenicSpot kScenicExtra[] = {
    // 上海
    {"外滩", "上海"},           {"豫园", "上海"},         {"东方明珠", "上海"},
    {"上海博物馆", "上海"},     {"田子坊", "上海"},       {"朱家角古镇", "上海"},
    {"南京路步行街", "上海"},   {"上海中心大厦", "上海"},
    // 南京
    {"中山陵", "南京"},         {"夫子庙", "南京"},       {"总统府", "南京"},
    {"玄武湖", "南京"},
    // 成都
    {"宽窄巷子", "成都"},       {"武侯祠", "成都"},       {"杜甫草堂", "成都"},
    {"锦里", "成都"},
    // 西安
    {"兵马俑", "西安"},         {"大雁塔", "西安"},       {"华清宫", "西安"},
    {"西安城墙", "西安"},
    // 武汉
    {"黄鹤楼", "武汉"},         {"东湖", "武汉"},         {"湖北省博物馆", "武汉"},
    {"户部巷", "武汉"},
    // 广州
    {"陈家祠", "广州"},         {"沙面", "广州"},         {"白云山", "广州"},
    {"广州塔", "广州"},
    // 深圳
    {"世界之窗", "深圳"},       {"欢乐谷", "深圳"},       {"大梅沙", "深圳"},
    // 天津
    {"天津之眼", "天津"},       {"五大道", "天津"},       {"古文化街", "天津"},
    // 重庆
    {"洪崖洞", "重庆"},         {"磁器口", "重庆"},       {"解放碑", "重庆"},
    // 长沙
    {"岳麓山", "长沙"},         {"橘子洲", "长沙"},       {"湖南省博物馆", "长沙"},
    // 合肥
    {"包公园", "合肥"},         {"李鸿章故居", "合肥"},   {"三河古镇", "合肥"},
    // 郑州
    {"少林寺", "郑州"},         {"黄河风景名胜区", "郑州"}, {"河南博物院", "郑州"},
    // 兰州
    {"中山桥", "兰州"},
    // 长春
    {"伪满皇宫", "长春"},       {"净月潭", "长春"},
    // 哈尔滨
    {"中央大街", "哈尔滨"},     {"圣索菲亚教堂", "哈尔滨"}, {"太阳岛", "哈尔滨"},
    // 济南
    {"趵突泉", "济南"},         {"大明湖", "济南"},         {"千佛山", "济南"},
    // 沈阳
    {"沈阳故宫", "沈阳"},
    // 昆明
    {"滇池", "昆明"},           {"石林", "昆明"},           {"翠湖", "昆明"},
    // 南昌
    {"滕王阁", "南昌"},         {"八一起义纪念馆", "南昌"},
    // 南宁
    {"青秀山", "南宁"},         {"南湖公园", "南宁"},
    // 海口
    {"骑楼老街", "海口"},       {"假日海滩", "海口"},
    // 福州
    {"三坊七巷", "福州"},       {"鼓山", "福州"},
    // 贵阳
    {"甲秀楼", "贵阳"},         {"黔灵山", "贵阳"},
    // 乌鲁木齐
    {"国际大巴扎", "乌鲁木齐"},
};
const int kScenicMainCount =
    static_cast<int>(sizeof(kScenicMain) / sizeof(kScenicMain[0]));
const int kScenicExtraCount =
    static_cast<int>(sizeof(kScenicExtra) / sizeof(kScenicExtra[0]));

const char* kCampusNames[] = {
    "北京大学",   "清华大学",   "北京邮电大学", "复旦大学",   "上海交通大学", "浙江大学",
    "南京大学",   "武汉大学",   "中山大学",     "厦门大学",   "四川大学",     "西安交通大学",
    "哈尔滨工业大学", "华中科技大学", "同济大学", "南开大学",   "天津大学",     "山东大学",
    "吉林大学",   "湖南大学",   "重庆大学",     "兰州大学",   "郑州大学",     "苏州大学",
    "深圳大学",   "北京航空航天大学", "北京理工大学", "中国人民大学", "中国科学技术大学", "东南大学",
};
const char* kCampusRegions[] = {
    "北京",       "北京",       "北京",         "上海",       "上海",         "杭州",
    "南京",       "武汉",       "广州",         "厦门",       "成都",         "西安",
    "哈尔滨",     "武汉",       "上海",         "天津",       "天津",         "济南",
    "长春",       "长沙",       "重庆",         "兰州",       "郑州",         "苏州",
    "深圳",       "北京",       "北京",         "北京",       "合肥",         "南京",
};
const int kCampusNameCount = static_cast<int>(sizeof(kCampusNames) / sizeof(kCampusNames[0]));

const char* kZones[] = {"主校区", "东区", "西区", "南校区", "北校区", "新校区", "老校区", "研院校区"};
const int kZoneCount = 8;

const char* kFacilityCats[] = {
    "商店", "饭店", "洗手间", "图书馆", "食堂", "超市", "咖啡馆", "医务室", "快递站", "停车场",
};
const int kFacilityCatCount = 10;

const char* kFacilityNames[10][6] = {
    {"便利店", "文创商店", "纪念品店", "山货铺", "报刊亭", "自助售货"},
    {"风味餐厅", "面馆", "快餐店", "素食馆", "烧烤屋", "茶餐厅"},
    {"东侧洗手间", "西侧洗手间", "中心洗手间", "北门洗手间", "湖畔洗手间", "南门洗手间"},
    {"图书馆", "阅览室", "自习室", "文献中心", "数字资源厅", "期刊室"},
    {"第一食堂", "第二食堂", "清真食堂", "教工餐厅", "风味食堂", "夜宵档口"},
    {"综合超市", "校园超市", "生鲜超市", "minimart", "地下超市", "便民超市"},
    {"咖啡厅", "书吧咖啡", "湖畔咖啡", "自习咖啡", "烘焙坊", "茶饮店"},
    {"校医院", "医务室", "急救点", "健康小屋", "心理咨询室", "药房"},
    {"快递驿站", "菜鸟驿站", "邮政服务点", "京东派", "顺丰站点", "包裹柜"},
    {"东停车场", "西停车场", "地下车库", "大巴停车场", "访客停车区", "非机动车棚"},
};

// 景区语义的设施名（与 kFacilityNames 一一对应同一批类别）。
// 校园版里的「校医院 / 第一食堂 / 快递驿站」出现在景区站点会显得串味。
const char* kScenicFacilityNames[10][6] = {
    {"景区便利店", "文创旗舰店", "非遗手作店", "地方特产店", "纪念品商亭", "自助售货机"},
    {"景区餐厅", "素斋馆", "风味小吃", "面馆", "烧烤屋", "茶餐厅"},
    {"东侧洗手间", "西侧洗手间", "游客中心洗手间", "北门洗手间", "湖畔洗手间", "南门洗手间"},
    {"游客阅览室", "文化书屋", "休憩书吧", "资料展陈室", "数字导览厅", "期刊角"},
    {"主餐厅", "团队餐厅", "清真餐厅", "职工餐厅", "风味餐厅", "夜宵档口"},
    {"景区超市", "山货超市", "生鲜便利店", "补给站", "文创超市", "便民商亭"},
    {"景区咖啡", "湖畔咖啡", "山顶茶室", "观景咖啡", "烘焙坊", "茶饮店"},
    {"游客医疗点", "景区医务室", "急救站", "健康小屋", "母婴室", "药房"},
    {"游客寄存点", "行李寄存处", "邮政服务点", "快递代收点", "失物招领处", "自助储物柜"},
    {"东停车场", "西停车场", "游客中心停车场", "大巴停车场", "团队停车区", "非机动车棚"},
};

const char* kBuildingNames[20] = {
    "主教学楼", "第一教学楼", "第二教学楼", "实验楼", "图书馆", "行政楼", "综合楼",
    "体育馆", "大礼堂", "学生活动中心", "第一宿舍楼", "第二宿舍楼", "第三宿舍楼",
    "研究生公寓", "国际交流中心", "创业孵化基地", "校史馆", "艺术中心", "天文台", "观景平台",
};

// 景区语义的地标名：此前景区也复用上面的校园建筑名，导致切换任意景点都显示
// 「主教学楼 / 第一宿舍楼」这类校园地名，看起来始终是同一所学校。
// 这里给景区一套独立地标名，与真实路网提取失败时的降级图保持一致语义。
const char* kScenicLandmarkNames[20] = {
    "游客中心", "主入口牌坊", "观景平台", "湖畔栈道", "山顶观景亭", "索道上站", "索道下站",
    "游船码头", "文化展馆", "非遗工坊", "特色茶室", "山门", "碑亭", "亲水平台",
    "林间步道口", "观鸟台", "古树广场", "主题邮局", "应急服务站", "北门集散中心",
};

}  // namespace

SiteInfo Dataset::siteInfo(int index) {
    SiteInfo info;
    info.index = index;
    if (index < 0) return info;
    const bool scenic = index < 100;
    info.kind = scenic ? SiteKind::Scenic : SiteKind::Campus;
    const int local = scenic ? index : index - 100;

    if (scenic && (local < kScenicMainCount ||
                   local - kScenicMainCount < kScenicExtraCount)) {
        // 景区：名称与城市都来自同一行，避免两表错位
        const ScenicSpot& spot = local < kScenicMainCount
                                     ? kScenicMain[local]
                                     : kScenicExtra[local - kScenicMainCount];
        info.name = spot.name;
        info.region = spot.region;
        return info;
    }

    // 校园（以及超出景区表的兜底）：30 个校名 × 4 轮校区后缀
    const char* base = scenic ? kScenicMain[local % kScenicMainCount].name
                              : kCampusNames[local % kCampusNameCount];
    const int round = local / (scenic ? kScenicMainCount : kCampusNameCount);
    std::string name(base);
    if (round > 0) {
        name += "·";
        name += kZones[round % kZoneCount];
    }
    info.name = name;
    info.region = scenic ? kScenicMain[local % kScenicMainCount].region
                         : kCampusRegions[local % kCampusNameCount];
    return info;
}

bool Dataset::buildSite(int index, DirectedGraph* graph, ArrayList<PoiInfo>* pois) {
    if (graph == nullptr) return false;
    if (index < 0 || index >= siteCount()) return false;

    graph->clear();
    if (pois) pois->clear();

    const SiteInfo info = siteInfo(index);
    Rng rng(static_cast<unsigned int>(index * 2654435761u + 12345u));

    const int cols = 7;
    const int rows = 7;
    const double spacing = 92.0;

    int grid[7][7];
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            char label[32];
            std::snprintf(label, sizeof(label), "R%02dC%02d", r, c);
            const double x = c * spacing + rng.between(-6.0, 6.0);
            const double y = r * spacing + rng.between(-6.0, 6.0);
            grid[r][c] = graph->addNode(label, x, y, NodeKind::Intersection);
        }
    }

    // 选取非对称的城市/园区干线骨架与 3 个局部交通热点（出入口闸口、核心游览/食堂区、次枢纽瓶颈），
    // 消除「全图规整红框 + 同步齐变」的失真规律感。
    const bool isCampus = (info.kind == SiteKind::Campus);
    const int arteryRow = 1 + rng.range(rows - 2);  // 1..5
    const int arteryCol = 1 + rng.range(cols - 2);  // 1..5
    const int gateEdgeSide = rng.range(4);          // 0=上 1=下 2=左 3=右
    const int gatePos = 1 + rng.range(cols - 2);
    int gateR = 0, gateC = gatePos;
    if (gateEdgeSide == 1) {
        gateR = rows - 1;
        gateC = gatePos;
    } else if (gateEdgeSide == 2) {
        gateR = gatePos;
        gateC = 0;
    } else if (gateEdgeSide == 3) {
        gateR = gatePos;
        gateC = cols - 1;
    }
    const NodeId gateNode = grid[gateR][gateC];
    const NodeId coreNode = grid[arteryRow][arteryCol];
    const int hubR = (arteryRow + 2 + rng.range(2)) % rows;
    const int hubC = (arteryCol + 2 + rng.range(2)) % cols;
    const NodeId hubNode = grid[hubR][hubC];

    struct Hotspot {
        double x;
        double y;
        double radius;
        double strength;
        DirectedGraph::TrafficProfile profile;
    };
    const Hotspot hotspots[3] = {
        {graph->node(gateNode).x, graph->node(gateNode).y, rng.between(155.0, 215.0),
         rng.between(0.78, 0.98), DirectedGraph::TrafficProfile::Commute},
        {graph->node(coreNode).x, graph->node(coreNode).y, rng.between(145.0, 210.0),
         rng.between(0.72, 0.95),
         isCampus ? DirectedGraph::TrafficProfile::CampusPulse
                  : DirectedGraph::TrafficProfile::ScenicMidday},
        {graph->node(hubNode).x, graph->node(hubNode).y, rng.between(115.0, 175.0),
         rng.between(0.62, 0.88), DirectedGraph::TrafficProfile::Bottleneck},
    };

    // 每条横向/纵向走廊拥有独立的平滑负荷、相位与波纹，避免相邻平行道路同质化
    double rowLoad[7], rowShift[7], rowPhase[7];
    double colLoad[7], colShift[7], colPhase[7];
    for (int i = 0; i < 7; ++i) {
        rowLoad[i] = rng.between(0.15, 0.92);
        rowShift[i] = rng.between(-0.62, 0.62);
        rowPhase[i] = rng.between(0.0, 6.2831853);
        colLoad[i] = rng.between(0.15, 0.92);
        colShift[i] = rng.between(-0.62, 0.62);
        colPhase[i] = rng.between(0.0, 6.2831853);
    }

    auto addRoad = [&](int u, int v, double idealSpeed, uint8_t mask, uint8_t roadClass,
                       double corridorLoad, double corridorShift, double corridorPhase) {
        const double len = graph->euclidean(static_cast<NodeId>(u), static_cast<NodeId>(v)) *
                           rng.between(1.02, 1.12);
        const double mx = 0.5 * (graph->node(u).x + graph->node(v).x);
        const double my = 0.5 * (graph->node(u).y + graph->node(v).y);

        double totalHot = 0.0;
        double bestHot = 0.0;
        DirectedGraph::TrafficProfile bestProf =
            isCampus ? DirectedGraph::TrafficProfile::CampusPulse
                     : DirectedGraph::TrafficProfile::Commute;
        for (int k = 0; k < 3; ++k) {
            const double dx = mx - hotspots[k].x;
            const double dy = my - hotspots[k].y;
            const double inv2r2 = 1.0 / (2.0 * hotspots[k].radius * hotspots[k].radius);
            const double inf = hotspots[k].strength * std::exp(-(dx * dx + dy * dy) * inv2r2);
            totalHot += inf;
            if (inf > bestHot) {
                bestHot = inf;
                bestProf = hotspots[k].profile;
            }
        }
        if (totalHot > 1.0) totalHot = 1.0;

        const double stress =
            0.44 * bestHot + 0.14 * (totalHot - bestHot) + 0.28 * corridorLoad +
            (roadClass == 2 ? 0.14 : (roadClass == 1 ? 0.04 : -0.05));
        double cOff = 0.97 - 0.11 * stress + rng.between(-0.02, 0.02);
        double cPeak = 0.84 - 0.66 * stress + rng.between(-0.04, 0.04);
        if (cOff > 0.99) cOff = 0.99;
        if (cOff < 0.78) cOff = 0.78;
        if (cPeak > 0.90) cPeak = 0.90;
        if (cPeak < 0.18) cPeak = 0.18;
        if (cPeak > cOff - 0.06) cPeak = cOff - 0.06;

        DirectedGraph::TrafficProfile prof = bestProf;
        if (bestHot < 0.30) {
            if (roadClass == 0 || corridorLoad < 0.48) {
                prof = DirectedGraph::TrafficProfile::QuietBackroad;
            } else if (!isCampus && roadClass >= 1 && corridorLoad > 0.65) {
                prof = DirectedGraph::TrafficProfile::ScenicMidday;
            } else {
                prof = isCampus ? DirectedGraph::TrafficProfile::CampusPulse
                                : DirectedGraph::TrafficProfile::Commute;
            }
        } else if (bestHot > 0.72 && roadClass >= 1 && corridorLoad > 0.58) {
            prof = DirectedGraph::TrafficProfile::Bottleneck;
        }

        const double shift = corridorShift + rng.between(-0.15, 0.15);
        const double phase = corridorPhase + (mx * 0.0028 + my * 0.0021);
        const double bias = (bestHot > 0.42) ? (0.20 * (bestHot - 0.35)) : 0.0;

        const EdgeId eid = graph->addEdge(u, v, len, idealSpeed, mask, cOff, cPeak, true);
        graph->setEdgeTraffic(eid, roadClass, prof, shift, phase, bias);
    };

    // 主干道（外环 + 内部十字干线）：支持快行交通（景区电瓶车 / 校园高速自行车道）
    const uint8_t majorMask = isCampus
                                  ? static_cast<uint8_t>(kModeWalk | kModeBike)
                                  : static_cast<uint8_t>(kModeWalk | kModeBike | kModeShuttle);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c + 1 < cols; ++c) {
            const bool isMajor =
                (r == 0 || r == rows - 1 || r == arteryRow);
            const uint8_t cls = isMajor ? 2 : 1;
            const double spd = isMajor ? rng.between(5.4, 6.6) : rng.between(3.0, 4.0);
            const uint8_t mask = isMajor ? majorMask
                                         : static_cast<uint8_t>(kModeWalk | kModeBike);
            addRoad(grid[r][c], grid[r][c + 1], spd, mask, cls,
                    rowLoad[r], rowShift[r], rowPhase[r]);
        }
    }
    for (int c = 0; c < cols; ++c) {
        for (int r = 0; r + 1 < rows; ++r) {
            const bool isMajor =
                (c == 0 || c == cols - 1 || c == arteryCol);
            const uint8_t cls = isMajor ? 2 : 1;
            const double spd = isMajor ? rng.between(5.4, 6.6) : rng.between(3.0, 4.0);
            const uint8_t mask = isMajor ? majorMask
                                         : static_cast<uint8_t>(kModeWalk | kModeBike);
            addRoad(grid[r][c], grid[r + 1][c], spd, mask, cls,
                    colLoad[c], colShift[c], colPhase[c]);
        }
    }
    // 对角林荫小道 / 园区捷径：仅限步行（与主干道快行交通形成清晰的混合交通取舍）
    for (int r = 0; r + 1 < rows; ++r) {
        for (int c = 0; c + 1 < cols; ++c) {
            if (((r + c) & 1) == 0) {
                addRoad(grid[r][c], grid[r + 1][c + 1], rng.between(1.45, 1.75), kModeWalk, 0,
                        0.5 * (rowLoad[r] + colLoad[c]) * 0.7,
                        0.5 * (rowShift[r] + colShift[c]),
                        0.5 * (rowPhase[r] + colPhase[c]));
            }
        }
    }

    // 建筑物：20 个
    const int buildingCount = 20;
    for (int i = 0; i < buildingCount; ++i) {
        const int r = rng.range(rows);
        const int c = rng.range(cols);
        const NodeId anchor = grid[r][c];
        const double ox = rng.between(-38.0, 38.0);
        const double oy = rng.between(-38.0, 38.0);
        NodeKind kind = NodeKind::Office;
        if (info.kind == SiteKind::Scenic) {
            kind = NodeKind::Attraction;
        } else if (i < 4) {
            kind = NodeKind::Teaching;
        } else if (i == 4) {
            kind = NodeKind::Library;
        } else if (i < 14) {
            kind = NodeKind::Dormitory;
        } else if (i < 17) {
            kind = NodeKind::Office;
        } else {
            kind = NodeKind::Attraction;
        }
        const NodeId id = graph->addNode(
            info.kind == SiteKind::Scenic ? kScenicLandmarkNames[i] : kBuildingNames[i],
            graph->node(anchor).x + ox, graph->node(anchor).y + oy, kind);
        const double len = std::sqrt(ox * ox + oy * oy) * rng.between(1.0, 1.25) + 6.0;
        const EdgeId bEid = graph->addEdge(id, anchor, len, 1.45, kModeWalk,
                                           rng.between(0.88, 0.98), rng.between(0.58, 0.84), true);
        graph->setEdgeTraffic(
            bEid, 0,
            isCampus ? DirectedGraph::TrafficProfile::CampusPulse
                     : DirectedGraph::TrafficProfile::ScenicMidday,
            rng.between(-0.45, 0.45), rng.between(0.0, 6.2831853), 0.04);
        if (pois) {
            PoiInfo p;
            p.nodeId = id;
            p.name = info.kind == SiteKind::Scenic ? kScenicLandmarkNames[i] : kBuildingNames[i];
            p.kind = kind;
            p.category = nodeKindName(kind);
            p.rating = rng.between(3.9, 4.9);
            p.heat = rng.between(500.0, 9800.0);
            pois->pushBack(p);
        }
    }

    // 服务设施：10 类，共 52 个
    const int facilityTotal = 52;
    for (int i = 0; i < facilityTotal; ++i) {
        const int cat = i % kFacilityCatCount;
        const int serial = i / kFacilityCatCount;
        const int nameIdx = serial < 6 ? serial : (serial % 6);
        const char* const (*nameTable)[6] =
            (info.kind == SiteKind::Scenic) ? kScenicFacilityNames : kFacilityNames;
        char name[64];
        if (serial < 6) {
            std::snprintf(name, sizeof(name), "%s", nameTable[cat][nameIdx]);
        } else {
            std::snprintf(name, sizeof(name), "%s%d号", nameTable[cat][nameIdx], serial / 6 + 1);
        }
        const int r = rng.range(rows);
        const int c = rng.range(cols);
        const NodeId anchor = grid[r][c];
        const double ox = rng.between(-30.0, 30.0);
        const double oy = rng.between(-30.0, 30.0);
        const NodeId id = graph->addNode(name, graph->node(anchor).x + ox,
                                         graph->node(anchor).y + oy, NodeKind::Facility);
        const double len = std::sqrt(ox * ox + oy * oy) * rng.between(1.0, 1.2) + 4.0;
        const EdgeId fEid = graph->addEdge(id, anchor, len, 1.45, kModeWalk,
                                           rng.between(0.90, 0.99), rng.between(0.64, 0.88), true);
        graph->setEdgeTraffic(
            fEid, 0,
            (cat == 1 || cat == 4) ? (isCampus ? DirectedGraph::TrafficProfile::CampusPulse
                                               : DirectedGraph::TrafficProfile::ScenicMidday)
                                   : DirectedGraph::TrafficProfile::QuietBackroad,
            rng.between(-0.45, 0.45), rng.between(0.0, 6.2831853), 0.02);
        if (pois) {
            PoiInfo p;
            p.nodeId = id;
            p.name = name;
            p.kind = NodeKind::Facility;
            p.category = kFacilityCats[cat];
            p.rating = rng.between(3.5, 4.8);
            p.heat = rng.between(100.0, 4200.0);
            pois->pushBack(p);
        }
    }
    return true;
}

namespace {
ArrayList<std::string> splitCsv(const std::string& line) {
    ArrayList<std::string> out;
    std::string cur;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ',' || c == '\t' || c == ';') {
            out.pushBack(cur);
            cur.clear();
        } else if (c != '\r' && c != '\n') {
            cur.push_back(c);
        }
    }
    out.pushBack(cur);
    return out;
}
}  // namespace

bool Dataset::loadNodesCsv(const std::string& path, DirectedGraph* graph, ArrayList<PoiInfo>* pois) {
    if (graph == nullptr) return false;
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        ArrayList<std::string> f = splitCsv(line);
        if (f.size() < 5) continue;
        if (first) {
            first = false;
            if (f[0] == "id" || f[0] == "ID") continue;  // 跳过表头
        }
        const int id = std::atoi(f[0].c_str());
        const NodeKind kind = static_cast<NodeKind>(std::atoi(f[4].c_str()));
        graph->addNode(f[1], std::atof(f[2].c_str()), std::atof(f[3].c_str()), kind);
        if (pois && kind != NodeKind::Intersection) {
            PoiInfo p;
            p.nodeId = id;
            p.name = f[1];
            p.kind = kind;
            p.category = nodeKindName(kind);
            if (f.size() > 5) p.rating = std::atof(f[5].c_str());
            if (f.size() > 6) p.heat = std::atof(f[6].c_str());
            pois->pushBack(p);
        }
    }
    return graph->nodeCount() > 0;
}

bool Dataset::loadEdgesCsv(const std::string& path, DirectedGraph* graph) {
    if (graph == nullptr) return false;
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        ArrayList<std::string> f = splitCsv(line);
        if (f.size() < 6) continue;
        if (first) {
            first = false;
            if (f[0] == "from") continue;
        }
        const int u = std::atoi(f[0].c_str());
        const int v = std::atoi(f[1].c_str());
        const double len = std::atof(f[2].c_str());
        const double spd = std::atof(f[3].c_str());
        const uint8_t mask = static_cast<uint8_t>(std::atoi(f[4].c_str()));
        const double cOff = std::atof(f[5].c_str());
        const double cPeak = f.size() > 6 ? std::atof(f[6].c_str()) : cOff;
        const bool bidir = f.size() > 7 ? (std::atoi(f[7].c_str()) != 0) : true;
        graph->addEdge(u, v, len, spd, mask, cOff, cPeak, bidir);
    }
    return graph->arcCount() > 0;
}

}  // namespace ts
