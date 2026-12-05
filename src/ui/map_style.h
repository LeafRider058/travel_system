// src/ui/map_style.h
// 矢量地图样式表：按 zoom 层级给出一套绘制参数。
//
// 功能：把「线宽、字号、颜色、LOD 可见层级」从几何数据里剥离出来，
//       使得同一份矢量几何在不同缩放层级下用不同精度绘制。
// 关键点：所有宽度与字号都以**屏幕像素**为单位，绘制时由 MapRenderer
//         除以当前视图 scale 换算到场景单位，从而保证放大后不膨胀。
// 时间复杂度：O(1)（按层级查表）。
// 空间复杂度：O(1)。
#pragma once

#include <QColor>
#include <QString>

namespace travel::ui {

struct MapStyle {
    int zoom = 16;

    // 道路（屏幕像素）
    double mainCorePx = 3.2;
    double mainCasingPx = 6.4;
    double minorCorePx = 1.8;
    double minorCasingPx = 3.6;
    QColor mainCore = QColor(255, 255, 255);
    QColor mainCasing = QColor(203, 213, 225);
    QColor minorCore = QColor(255, 255, 255);
    QColor minorCasing = QColor(226, 232, 240);
    bool drawCasing = true;

    // 建筑（屏幕像素）
    int buildingMinZoom = 15;
    double buildingStrokePx = 0.8;
    // 建筑填充要与浅色底图拉开对比，否则在 2 万级缩放下几乎看不见。
    QColor buildingFill = QColor(203, 213, 225);
    QColor buildingStroke = QColor(148, 163, 184);

    // 注记（屏幕像素）
    int labelMinZoom = 13;
    int facilityLabelMinZoom = 16;
    double labelPx = 10.5;
    double facilityLabelPx = 9.0;
    double labelPaddingPx = 3.0;
    QColor labelBg = QColor(255, 255, 255, 232);
    QColor labelBorder = QColor(15, 23, 42, 70);
    QColor labelText = QColor(15, 23, 42);

    // 背景
    QColor background = QColor(242, 245, 240);

    static MapStyle forZoom(int zoom);
};

}  // namespace travel::ui
