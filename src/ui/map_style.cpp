// src/ui/map_style.cpp
// 分档样式表实现。
#include "map_style.h"

namespace travel::ui {

MapStyle MapStyle::forZoom(int zoom) {
    MapStyle s;
    s.zoom = zoom;

    // 低层级：突出主干道，次要道路收细；高层级：道路铺开、可画描边
    if (zoom <= 13) {
        s.mainCorePx = 2.6;
        s.mainCasingPx = 5.2;
        s.minorCorePx = 1.2;
        s.minorCasingPx = 2.4;
        s.drawCasing = false;
        s.buildingMinZoom = 16;
        s.labelMinZoom = 14;
        s.labelPx = 10.0;
    } else if (zoom == 14) {
        s.mainCorePx = 2.8;
        s.mainCasingPx = 5.6;
        s.minorCorePx = 1.4;
        s.minorCasingPx = 2.8;
        s.drawCasing = false;
        s.buildingMinZoom = 16;
        s.labelMinZoom = 14;
        s.labelPx = 10.0;
    } else if (zoom == 15) {
        s.mainCorePx = 3.0;
        s.mainCasingPx = 6.0;
        s.minorCorePx = 1.6;
        s.minorCasingPx = 3.2;
        s.drawCasing = true;
        s.buildingMinZoom = 15;
        s.labelMinZoom = 13;
        s.labelPx = 10.5;
    } else if (zoom == 16) {
        s.mainCorePx = 3.2;
        s.mainCasingPx = 6.4;
        s.minorCorePx = 1.8;
        s.minorCasingPx = 3.6;
        s.labelPx = 10.5;
    } else if (zoom == 17) {
        s.mainCorePx = 3.6;
        s.mainCasingPx = 7.2;
        s.minorCorePx = 2.0;
        s.minorCasingPx = 4.0;
        s.labelPx = 11.0;
        s.facilityLabelPx = 9.5;
    } else {  // 18 及以上
        s.mainCorePx = 4.0;
        s.mainCasingPx = 8.0;
        s.minorCorePx = 2.2;
        s.minorCasingPx = 4.4;
        s.labelPx = 11.5;
        s.facilityLabelPx = 10.0;
    }
    if (darkSkin) {
        // 标签文字要单独提亮：它本身是深色字，走 mapSkin 的亮度规则会被当成
        // 「本来就是深色」而保持不变，结果就是深底深字。
        s.background = QColor(16, 23, 36);
        s.mainCore = QColor(58, 74, 102);
        s.mainCasing = QColor(21, 29, 44);
        s.minorCore = QColor(42, 55, 82);
        s.minorCasing = QColor(21, 29, 44);
        s.buildingFill = QColor(24, 34, 52);
        s.buildingStroke = QColor(42, 55, 82);
        s.labelBg = QColor(27, 37, 55, 232);
        s.labelBorder = QColor(148, 163, 184, 70);
        s.labelText = QColor(216, 225, 239);
    }

    return s;
}

}  // namespace travel::ui
