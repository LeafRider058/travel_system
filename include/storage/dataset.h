// include/storage/dataset.h
// 站点与路网数据：内置可复现的程序化生成器（用于演示与压测）+ CSV 导入接口
// 说明：成员 B 负责真实采集数据，本模块提供统一接入点与兜底数据集
#pragma once

#include <string>

#include "common/types.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"

namespace ts {

struct SiteInfo {
    int index = 0;
    std::string name;
    SiteKind kind = SiteKind::Scenic;
    std::string region;
};

struct PoiInfo {
    NodeId nodeId = kInvalidNode;
    std::string name;
    std::string category;   // 景点 / 教学楼 / 食堂 / 洗手间 ...
    NodeKind kind = NodeKind::Attraction;
    double rating = 4.5;
    double heat = 1000.0;
};

class Dataset {
public:
    // 课程规模要求：>= 200 个景区/校园
    static int siteCount() { return 220; }
    static SiteInfo siteInfo(int index);

    // 生成指定站点的路网（>=20 建筑、>=10 类 >=50 设施、>=200 条有向边）
    // 返回 false 表示索引非法
    static bool buildSite(int index, DirectedGraph* graph, ArrayList<PoiInfo>* pois);

    // CSV 导入：nodes.csv(id,name,x,y,kind) / edges.csv(from,to,length,idealSpeed,mask,cOff,cPeak,bidir)
    static bool loadNodesCsv(const std::string& path, DirectedGraph* graph,
                             ArrayList<PoiInfo>* pois);
    static bool loadEdgesCsv(const std::string& path, DirectedGraph* graph);
};

}  // namespace ts
