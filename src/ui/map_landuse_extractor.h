// src/ui/map_landuse_extractor.h
// 从真实高德 2D 平面图拼图（webrd0x style=8）中按真实地理像素分布提取
// 湖泊水系、公园绿化带、校园/广场功能区与真实建筑楼房的矢量轮廓多边形。
//
// 坐标约定：与 MapRoadExtractor 完全同源——像素 (px, py) 映射为场景坐标
// (worldOrigin.x() + px * metersPerPx, worldOrigin.y() + py * metersPerPx)，
// 保证真实湖泊、绿地、楼房与真实提取的路网 1:1 像素级精准对齐。
#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <cstdint>

namespace travel::ui {

enum class LanduseKind : uint8_t {
    Water = 0,        // 真实湖泊 / 河流 / 护城河
    Green = 1,        // 真实公园 / 树林 / 绿化带 / 球场草坪
    CampusPlaza = 2,  // 真实校园教育用地 / 广场区块
    Building = 3,     // 真实建筑楼房轮廓（含市区暖灰楼与高校浅蓝灰教学楼）
    Sports = 4        // 真实操场塑胶跑道 / 运动场
};

struct ExtractedLandusePolygon {
    LanduseKind kind = LanduseKind::Building;
    QVector<QPointF> worldPoints;  // 场景坐标系下的闭合多边形顶点
    QRectF bounds;                 // 预计算的世界包围盒，加速瓦片相交裁剪
    double areaPx = 0.0;           // 原始网格像素面积（用于区分大型地标建筑与普通楼房）
};

class MapLanduseExtractor {
public:
    // 从高德 2D 平面图拼图提取所有真实地理区块多边形（毫秒级，纯 CPU 无外部依赖）
    static QVector<ExtractedLandusePolygon> extractFromAmap2D(const QImage& stitchedAmap2D,
                                                              double metersPerPx,
                                                              const QPointF& worldOrigin);
};

}  // namespace travel::ui
