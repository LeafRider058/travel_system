// src/ui/map_road_extractor.h
// 基于高德纯路网图层（style=8&ltype=2 透明 PNG）的真实矢量路网提取器：
// Zhang-Suen 形态学骨架提取 + 路口聚类 + Douglas-Peucker 弯道追踪，
// 生成 100% 严格贴合真实地图每一条弯道与路口的 DirectedGraph。
#pragma once

#include <QImage>

#include "common/types.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"
#include "storage/dataset.h"

namespace travel::ui {

class MapRoadExtractor {
public:
    // 输入拼接后的高德纯路网透明图层（style=8&ltype=2，仅道路像素不透明）与每像素米数，
    // 输出 100% 沿真实道路中心线生成的 DirectedGraph 与地标 POI 列表。
    static bool extractFromRoadOnlyLayer(const QImage& roadOnlyImage,
                                         double metersPerPx,
                                         const ts::SiteInfo& site,
                                         ts::DirectedGraph* outGraph,
                                         ts::ArrayList<ts::PoiInfo>* outPois);
};

}  // namespace travel::ui
