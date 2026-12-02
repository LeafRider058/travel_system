// src/ui/map_road_extractor.h
// 基于真实高德 2D 瓦片图像的智能路网提取器：
// 自动识别真实水域（避水绕湖）与真实道路像素走廊，生成与真实地图 1:1 像素对齐的 DirectedGraph
#pragma once

#include <QImage>

#include "common/types.h"
#include "ds/array_list.h"
#include "ds/directed_graph.h"
#include "storage/dataset.h"

namespace travel::ui {

class MapRoadExtractor {
public:
    // 输入拼接后的高德 2D 瓦片图像（如 1024x768）与每像素对应的真实米数，
    // 输出与真实地图逐像素对齐的有向路网图与站点 POI 列表。
    static bool extractFromAmapImage(const QImage& amap2dImage,
                                     double metersPerPx,
                                     const ts::SiteInfo& site,
                                     ts::DirectedGraph* outGraph,
                                     ts::ArrayList<ts::PoiInfo>* outPois);
};

}  // namespace travel::ui
