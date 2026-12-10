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
        s.buildingFill = QColor(30, 41, 59);
        s.buildingStroke = QColor(56, 73, 102);
        s.landmarkBuildingFill = QColor(44, 52, 72);
        s.landmarkBuildingStroke = QColor(78, 92, 122);
        s.blockBuildingFill = QColor(24, 34, 50);
        s.blockBuildingStroke = QColor(42, 56, 80);
        s.buildingShadow = QColor(6, 10, 18, 120);
        s.greenFill = QColor(23, 46, 38);
        s.greenStroke = QColor(34, 68, 56);
        s.parkFill = QColor(20, 41, 35);
        s.parkStroke = QColor(31, 61, 51);
        s.plazaFill = QColor(24, 34, 48);
        s.plazaStroke = QColor(42, 56, 76);
        s.sportsFill = QColor(62, 36, 42);
        s.sportsStroke = QColor(88, 50, 58);
        s.waterFill = QColor(18, 46, 74);
        s.waterStroke = QColor(34, 78, 120);
        s.waterRipple = QColor(56, 118, 176, 110);
        s.labelBg = QColor(27, 37, 55, 232);
        s.labelBorder = QColor(148, 163, 184, 70);
        s.labelText = QColor(216, 225, 239);
    }

    return s;
}

}  // namespace travel::ui
