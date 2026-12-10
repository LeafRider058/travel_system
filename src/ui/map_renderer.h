// src/ui/map_renderer.h
// 矢量瓦片渲染器：把 VectorTile 里的矢量几何用 QPainterPath 现画到设备（屏幕）坐标系。
//
// 功能：
//   1. 几何按「瓦片局部坐标 -> 场景坐标 -> 屏幕坐标」逐帧重新栅格化，
//      因此任意放大倍数下都是新的矢量描边，而不是拉伸位图；
//   2. 线宽与字号直接以屏幕像素给定，与视图 scale 无关，放大后不膨胀；
//   3. 注记按 rank 优先级做贪心避让，同一帧内跨瓦片共享同一张占位表，保证不重叠。
// 时间复杂度：O(单帧要素数 × 每要素点数) + O(注记数 × 已占矩形数)。
// 空间复杂度：O(单帧注记数)。
// 边界条件：
//   - 未设置样式时用默认样式；
//   - 空瓦片直接跳过；
//   - 屏幕外要素由 Qt 的裁剪自然丢弃，不额外判整。
#pragma once

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>
#include <QTransform>
#include <QVector>
#include <functional>

#include "map_style.h"
#include "vector_tile.h"

namespace travel::ui {

class MapRenderer {
public:
    MapRenderer();

    void setStyle(const MapStyle& style) { style_ = style; }
    const MapStyle& style() const { return style_; }

    // 一帧开始：清空注记占位表。多张瓦片共用一帧时，必须在第一张之前调用一次。
    void beginFrame();
    void endFrame() { occupied_.clear(); }

    // 本帧的「设备像素 / 场景单位」比例。样式里的线宽、字号都以屏幕像素给出，
    // 绘制时统一除以该比例换算成场景单位，于是放大后不会跟着膨胀。
    void setViewScale(double scale) { viewScale_ = (scale > 1e-9 ? scale : 1.0); }
    double viewScale() const { return viewScale_; }

    // 是否绘制「服务设施」级注记（rank >= 5）。默认关闭，避免低层级注记过密。
    void setShowFacilityLabels(bool on) { showFacilityLabels_ = on; }
    bool showFacilityLabels() const { return showFacilityLabels_; }

    // 是否在矢量瓦片中绘制「服务设施」矢量图标徽章（高德平面图开启，纯路网可关闭以区分）
    void setShowFacilityIcons(bool on) { showFacilityIcons_ = on; }
    bool showFacilityIcons() const { return showFacilityIcons_; }


    // 道路着色回调：入参为该要素（props 里有 eid / cls），返回填充色；为空则用样式默认色
    void setRoadColorFn(std::function<QColor(const TileFeature&)> fn) { roadColorFn_ = std::move(fn); }

    // tileToScreen：把「瓦片局部坐标(0..extent)」直接变换到屏幕像素坐标的矩阵
    void drawLayer(QPainter* painter,
                   TileLayerId layer,
                   const VectorTile& tile,
                   const QTransform& tileToScreen) const;

    // 返回本帧成功排布的注记数量（诊断用）
    int laidOutLabels() const { return laidOutLabels_; }

private:
    // 屏幕像素 -> 场景单位（绘制发生在场景坐标系，painter 自带「场景 -> 设备」变换）
    double px(double screenPx) const;
    QPainterPath buildPath(const TileFeature& f, const QTransform& t) const;
    void drawLanduse(QPainter* painter, const VectorTile& tile, const QTransform& t) const;
    void drawWater(QPainter* painter, const VectorTile& tile, const QTransform& t) const;
    void drawRoads(QPainter* painter, const VectorTile& tile, const QTransform& t) const;
    void drawBuildings(QPainter* painter, const VectorTile& tile, const QTransform& t) const;
    void drawLabels(QPainter* painter, const VectorTile& tile, const QTransform& t) const;
    void drawVectorIconBadge(QPainter* painter, const QPointF& center, int iconCode, double radiusPx) const;
    bool tryPlaceLabel(const QRectF& rect) const;

    MapStyle style_;
    mutable QVector<QRectF> occupied_;
    std::function<QColor(const TileFeature&)> roadColorFn_;
    double viewScale_ = 1.0;
    bool showFacilityLabels_ = false;
    bool showFacilityIcons_ = true;
    mutable int laidOutLabels_ = 0;
};

}  // namespace travel::ui
