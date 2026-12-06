// src/ui/map_tiles.cpp
#include "map_tiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileInfoList>
#include <QString>
#include <cmath>

namespace travel::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool outOfChina(double lat, double lon) {
    return (lon < 72.004 || lon > 137.8347 || lat < 0.8293 || lat > 55.8271);
}

double transformLat(double x, double y) {
    double ret = -100.0 + 2.0 * x + 3.0 * y + 0.2 * y * y + 0.1 * x * y +
                 0.2 * std::sqrt(std::fabs(x));
    ret += (20.0 * std::sin(6.0 * x * kPi) + 20.0 * std::sin(2.0 * x * kPi)) * 2.0 / 3.0;
    ret += (20.0 * std::sin(y * kPi) + 40.0 * std::sin(y / 3.0 * kPi)) * 2.0 / 3.0;
    ret += (160.0 * std::sin(y / 12.0 * kPi) + 320.0 * std::sin(y * kPi / 30.0)) * 2.0 / 3.0;
    return ret;
}

double transformLon(double x, double y) {
    double ret = 300.0 + x + 2.0 * y + 0.1 * x * x + 0.1 * x * y +
                 0.1 * std::sqrt(std::fabs(x));
    ret += (20.0 * std::sin(6.0 * x * kPi) + 20.0 * std::sin(2.0 * x * kPi)) * 2.0 / 3.0;
    ret += (20.0 * std::sin(x * kPi) + 40.0 * std::sin(x / 3.0 * kPi)) * 2.0 / 3.0;
    ret += (150.0 * std::sin(x / 12.0 * kPi) + 300.0 * std::sin(x / 30.0 * kPi)) * 2.0 / 3.0;
    return ret;
}

}  // namespace

void wgs84ToGcj02(double wgsLat, double wgsLon, double& gcjLat, double& gcjLon) {
    if (outOfChina(wgsLat, wgsLon)) {
        gcjLat = wgsLat;
        gcjLon = wgsLon;
        return;
    }
    constexpr double a = 6378245.0;
    constexpr double ee = 0.00669342162296594323;
    double dLat = transformLat(wgsLon - 105.0, wgsLat - 35.0);
    double dLon = transformLon(wgsLon - 105.0, wgsLat - 35.0);
    const double radLat = wgsLat / 180.0 * kPi;
    double magic = std::sin(radLat);
    magic = 1.0 - ee * magic * magic;
    const double sqrtMagic = std::sqrt(magic);
    dLat = (dLat * 180.0) / ((a * (1.0 - ee)) / (magic * sqrtMagic) * kPi);
    dLon = (dLon * 180.0) / (a / sqrtMagic * std::cos(radLat) * kPi);
    gcjLat = wgsLat + dLat;
    gcjLon = wgsLon + dLon;
}

void latLonToFracTileXY(double lat, double lon, int zoom, double& fx, double& fy) {
    const double n = std::pow(2.0, zoom);
    fx = (lon + 180.0) / 360.0 * n;
    const double rad = lat * kPi / 180.0;
    fy = (1.0 - std::log(std::tan(rad) + 1.0 / std::cos(rad)) / kPi) / 2.0 * n;
}

double metersPerPixel(double gcjLat, int zoom) {
    return 156543.03392 * std::cos(gcjLat * kPi / 180.0) / std::pow(2.0, zoom);
}

QString amapVectorTileUrl(int x, int y, int z, int serverIdx) {
    return QStringLiteral("https://webrd0%1.is.autonavi.com/appmaptile?"
                          "lang=zh_cn&size=1&scale=1&style=8&x=%2&y=%3&z=%4")
        .arg(serverIdx)
        .arg(x)
        .arg(y)
        .arg(z);
}

QString amapSatelliteTileUrl(int x, int y, int z, int serverIdx) {
    return QStringLiteral("https://webst0%1.is.autonavi.com/appmaptile?style=6&x=%2&y=%3&z=%4")
        .arg(serverIdx)
        .arg(x)
        .arg(y)
        .arg(z);
}

QString amapLabelTileUrl(int x, int y, int z, int serverIdx) {
    return QStringLiteral("https://webst0%1.is.autonavi.com/appmaptile?style=8&x=%2&y=%3&z=%4")
        .arg(serverIdx)
        .arg(x)
        .arg(y)
        .arg(z);
}

QString tileCachePath(const QString& layerKey, int z, int x, int y) {
    QDir().mkpath(QStringLiteral("cache/tiles"));
    return QStringLiteral("cache/tiles/%1_%2_%3_%4.png").arg(layerKey).arg(z).arg(x).arg(y);
}

void pruneTileCacheIfNeeded(int maxFiles) {
    // 每 64 次写入才真正扫一次目录：单张瓦片落盘不能被 O(n) 的 stat 拖慢
    static int callCounter = 0;
    if ((++callCounter % 64) != 0) return;

    QDir dir(QStringLiteral("cache/tiles"));
    if (!dir.exists()) return;

    const QFileInfoList files = dir.entryInfoList(QStringList{QStringLiteral("*.png")},
                                                  QDir::Files,
                                                  QDir::Time | QDir::Reversed);
    if (files.size() <= maxFiles) return;

    // QDir::Time 默认新→旧，叠加 Reversed 后变成 旧→新，从头部删即可
    const int target = maxFiles * 7 / 10;
    int remaining = files.size();
    for (const QFileInfo& fi : files) {
        if (remaining <= target) break;
        if (QFile::remove(fi.absoluteFilePath())) --remaining;
    }
}

SiteGeo siteGeoFor(const ts::SiteInfo& info) {
    static const SiteGeo kScenicCoords[30] = {
        {30.2528, 120.1415, 16},  // 0 西湖（孤山/白堤/北山街核心区）
        {30.1333, 118.1667, 15},  // 1 黄山
        {39.9999, 116.2705, 16},  // 2 颐和园
        {36.2561, 117.1008, 15},  // 3 泰山
        {29.3256, 110.4342, 15},  // 4 张家界
        {33.2000, 103.9170, 15},  // 5 九寨沟
        {26.8721, 100.2345, 17},  // 6 丽江古城
        {24.4475, 118.0622, 17},  // 7 鼓浪屿
        {42.0061, 128.0558, 14},  // 8 长白山
        {29.2481, 117.8619, 16},  // 9 婺源
        {29.5205, 103.3370, 15},  // 10 峨眉山
        {34.4793, 110.0890, 15},  // 11 华山
        {29.6050, 119.0420, 15},  // 12 千岛湖
        {27.6410, 117.9530, 15},  // 13 武夷山
        {30.0085, 122.3885, 16},  // 14 普陀山
        {35.4245, 113.3685, 15},  // 15 云台山
        {48.7070, 87.0120, 14},   // 16 喀纳斯
        {40.0360, 94.8090, 16},   // 17 莫高窟
        {37.2025, 112.1825, 17},  // 18 平遥古城
        {30.7460, 120.4830, 17},  // 19 乌镇
        {31.1160, 120.8465, 17},  // 20 周庄
        {27.7050, 100.7850, 15},  // 21 泸沽湖
        {27.0990, 100.1760, 14},  // 22 玉龙雪山
        {27.8190, 99.7060, 16},   // 23 香格里拉
        {31.4820, 110.3510, 15},  // 24 神农架
        {28.3740, 121.0840, 15},  // 25 雁荡山
        {43.8860, 88.1340, 15},   // 26 天山天池
        {36.8900, 100.1900, 13},  // 27 青海湖
        {25.9918, 105.6660, 16},  // 28 黄果树
        {25.2740, 110.2960, 16},  // 29 桂林漓江
    };

    static const SiteGeo kCampusCoords[30] = {
        {39.9915, 116.3045, 17},  // 0 北京大学（未名湖）
        {40.0018, 116.3205, 17},  // 1 清华大学
        {39.9602, 116.3522, 17},  // 2 北京邮电大学（西土城主楼）
        {31.2989, 121.4970, 17},  // 3 复旦大学
        {31.0256, 121.4320, 17},  // 4 上海交通大学
        {30.3025, 120.0815, 17},  // 5 浙江大学
        {32.0566, 118.7735, 17},  // 6 南京大学
        {30.5363, 114.3590, 17},  // 7 武汉大学
        {23.0968, 113.2935, 17},  // 8 中山大学
        {24.4375, 118.0922, 17},  // 9 厦门大学
        {30.6305, 104.0790, 17},  // 10 四川大学
        {34.2465, 108.9785, 17},  // 11 西安交通大学
        {45.7432, 126.6260, 17},  // 12 哈尔滨工业大学
        {30.5135, 114.4085, 17},  // 13 华中科技大学
        {31.2830, 121.4970, 17},  // 14 同济大学
        {39.1030, 117.1610, 17},  // 15 南开大学
        {39.1095, 117.1605, 17},  // 16 天津大学
        {36.6750, 117.0530, 17},  // 17 山东大学
        {43.8220, 125.2700, 17},  // 18 吉林大学
        {28.1800, 112.9390, 17},  // 19 湖南大学
        {29.5665, 106.4590, 17},  // 20 重庆大学
        {36.0465, 103.8540, 17},  // 21 兰州大学
        {34.8170, 113.5305, 17},  // 22 郑州大学
        {31.3075, 120.6380, 17},  // 23 苏州大学
        {22.5335, 113.9315, 17},  // 24 深圳大学
        {39.9800, 116.3415, 17},  // 25 北京航空航天大学
        {39.9580, 116.3100, 17},  // 26 北京理工大学
        {39.9690, 116.3075, 17},  // 27 中国人民大学
        {31.8385, 117.2645, 17},  // 28 中国科学技术大学
        {32.0580, 118.7900, 17},  // 29 东南大学
    };

    const bool scenic = info.index < 100;
    const int local = scenic ? info.index : (info.index - 100);
    const int baseIdx = local % 30;
    const int zoneRound = local / 30;
    SiteGeo g = scenic ? kScenicCoords[baseIdx] : kCampusCoords[baseIdx];
    if (zoneRound > 0) {
        // 同一模板下多出来的站点，围绕母站点做小范围偏移，避免完全重合
        g.lat += ((zoneRound % 3) - 1) * 0.0025;
        g.lon += ((zoneRound / 3) - 1) * 0.0030;
    }
    return g;
}

}  // namespace travel::ui
