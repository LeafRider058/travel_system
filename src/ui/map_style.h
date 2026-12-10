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
#include <QtGlobal>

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
    int buildingMinZoom = 14;
    double buildingStrokePx = 0.85;
    // 高德平面图风格：暖米灰建筑块 + 立体右下投影，与底色和纯路网拉开层次
    QColor buildingFill = QColor(232, 227, 217);
    QColor buildingStroke = QColor(206, 198, 184);
    QColor landmarkBuildingFill = QColor(238, 224, 200);
    QColor landmarkBuildingStroke = QColor(208, 186, 152);
    QColor blockBuildingFill = QColor(238, 235, 228);
    QColor blockBuildingStroke = QColor(218, 213, 203);
    QColor buildingShadow = QColor(148, 140, 128, 62);

    // 区块土地利用（模仿高德 2D 平面图：绿化带、公园、广场、湖泊水系）
    QColor greenFill = QColor(205, 235, 196);
    QColor greenStroke = QColor(174, 218, 162);
    QColor parkFill = QColor(217, 240, 208);
    QColor parkStroke = QColor(186, 224, 174);
    QColor plazaFill = QColor(232, 237, 241);
    QColor plazaStroke = QColor(208, 217, 226);
    QColor sportsFill = QColor(235, 200, 196);
    QColor sportsStroke = QColor(214, 168, 163);
    QColor waterFill = QColor(170, 218, 255);
    QColor waterStroke = QColor(126, 194, 247);
    QColor waterRipple = QColor(216, 238, 255, 190);

    // 注记（屏幕像素）
    int labelMinZoom = 13;
    int facilityLabelMinZoom = 16;
    double labelPx = 10.5;
    double facilityLabelPx = 9.0;
    double labelPaddingPx = 3.0;
    QColor labelBg = QColor(255, 255, 255, 236);
    QColor labelBorder = QColor(15, 23, 42, 68);
    QColor labelText = QColor(30, 41, 59);

    // 背景（高德平面图柔和暖灰底色）
    QColor background = QColor(244, 242, 237);

    // 深色皮肤开关。地图是 QPainter 自绘的，不走 QSS，换算器管不到，
    // 只能靠这个标志拿到当前主题（由 ThemeManager 在切换时写入）。
    static inline bool darkSkin = false;

    static MapStyle forZoom(int zoom);
};

// ---------------------------------------------------------------------------
// 底图皮肤：把浅色底图色换成深色底图色。
//
// 只动「底图」，不动「标注」：路线高亮、选点图钉这类高饱和色必须原样保留，
// 否则深色地图上路线就认不出来了。判定用亮度——底图色都是低饱和的浅灰绿，
// 品牌色则饱和且偏深，两者不会混淆。
// ---------------------------------------------------------------------------
inline QColor mapSkin(const QColor& c) {
    if (!MapStyle::darkSkin) return c;
    const qreal mx = qMax(c.redF(), qMax(c.greenF(), c.blueF()));
    const qreal mn = qMin(c.redF(), qMin(c.greenF(), c.blueF()));
    const qreal l = (mx + mn) / 2.0;
    // 纯白在底图里是「道路芯线」，要比底色亮一档，否则路网直接消失
    if (l >= 0.98) return QColor(58, 74, 102);
    if (l >= 0.90) return QColor(16, 23, 36);   // 底图底色
    if (l >= 0.78) return QColor(24, 34, 52);   // 次级底 / 建筑
    if (l >= 0.60) return QColor(42, 55, 82);   // 描边 / 建筑轮廓
    return c;
}

}  // namespace travel::ui
