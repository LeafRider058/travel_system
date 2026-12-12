// src/ui/map_tiles.cpp
#include "map_tiles.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileInfoList>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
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

QString amapPoiLabelTileUrl(int x, int y, int z, int serverIdx) {
    return QStringLiteral("https://webst0%1.is.autonavi.com/appmaptile?style=8&ltype=4&x=%2&y=%3&z=%4")
        .arg(serverIdx)
        .arg(x)
        .arg(y)
        .arg(z);
}

QString amapRoadTileUrl(int x, int y, int z, int serverIdx) {
    return QStringLiteral("https://webst0%1.is.autonavi.com/appmaptile?style=8&ltype=2&x=%2&y=%3&z=%4")
        .arg(serverIdx)
        .arg(x)
        .arg(y)
        .arg(z);
}

namespace {

QString g_tileProxyOverride;

QString loadConfiguredTileServerBaseUrl() {
    if (!g_tileProxyOverride.isEmpty()) return g_tileProxyOverride;
    const QString envUrl = QProcessEnvironment::systemEnvironment().value(QStringLiteral("TS_SERVER_URL")).trimmed();
    if (!envUrl.isEmpty()) return envUrl;

    QString baseUrl = QStringLiteral("http://47.93.87.66:8710");
    bool enabled = true;
    const QString beside = QCoreApplication::applicationDirPath() + QStringLiteral("/config/server.json");
    const QString path = QFileInfo::exists(beside) ? beside : QStringLiteral("config/server.json");
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        file.close();
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            if (obj.contains(QStringLiteral("baseUrl"))) {
                baseUrl = obj.value(QStringLiteral("baseUrl")).toString().trimmed();
            }
            if (obj.contains(QStringLiteral("enabled"))) {
                enabled = obj.value(QStringLiteral("enabled")).toBool(true);
            }
        }
    }
    if (!enabled || baseUrl.isEmpty()) return QString();
    while (baseUrl.endsWith(QLatin1Char('/'))) baseUrl.chop(1);
    return baseUrl;
}

}  // namespace

void setTileProxyBaseUrl(const QString& baseUrl) {
    g_tileProxyOverride = baseUrl.trimmed();
    while (g_tileProxyOverride.endsWith(QLatin1Char('/'))) g_tileProxyOverride.chop(1);
}

QString serverTileUrl(const QString& layerKey, int x, int y, int z) {
    static QString cachedOverride;
    static QString cachedBaseUrl;
    static bool loaded = false;
    if (!loaded || g_tileProxyOverride != cachedOverride) {
        cachedBaseUrl = loadConfiguredTileServerBaseUrl();
        cachedOverride = g_tileProxyOverride;
        loaded = true;
    }
    if (cachedBaseUrl.isEmpty()) return QString();
    return QStringLiteral("%1/api/tiles/%2/%3/%4/%5.png")
        .arg(cachedBaseUrl, layerKey)
        .arg(z)
        .arg(x)
        .arg(y);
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
    // 100 个景区站点（0..29 主表 + 30..99 城市精选景区），与 dataset.cpp 中的
    // kScenicMain[30] + kScenicExtra[70] 一一严格对应，杜绝按 %30 回绕错配到其他城市。
    static const SiteGeo kScenicCoords[100] = {
        // ---- 0..29: kScenicMain ----
        // 注：高德 style=8&ltype=2 在 z14/z15 会隐藏大量山地/湖泊景区步道与栈道，
        // 故山地/自然景区统一优先 z16 并扩展至 6x4（大型湖泊 z15 配 5x4），
        // 确保框选出完整景区轮廓的同时 100% 命中真实道路与步道骨架。
        {30.2440, 120.1450, 15, 4, 3},  // 0 西湖（完整湖面/白堤/苏堤/孤山/湖滨核心区）
        {30.1333, 118.1667, 16, 5, 4},  // 1 黄山（光明顶/飞来石/核心步道区）
        {39.9999, 116.2705, 16, 4, 3},  // 2 颐和园
        {36.2561, 117.1008, 16, 5, 4},  // 3 泰山（南天门/玉皇顶步道区）
        {29.3256, 110.4342, 16, 5, 4},  // 4 张家界（武陵源核心区）
        {33.1636, 103.8980, 16, 5, 4},  // 5 九寨沟（诺日朗中心枢纽）
        {26.8721, 100.2345, 17, 4, 3},  // 6 丽江古城
        {24.4475, 118.0622, 17, 4, 3},  // 7 鼓浪屿
        {42.0360, 128.0570, 16, 6, 5},  // 8 长白山（天池北坡/长白瀑布/绿渊潭核心区）
        {29.2481, 117.8619, 16, 4, 3},  // 9 婺源
        {29.5740, 103.3930, 16, 5, 4},  // 10 峨眉山（清音阁/万年寺核心步道区）
        {34.4920, 110.0820, 16, 5, 4},  // 11 华山（北峰/主峰步道区）
        {29.5960, 119.0180, 15, 5, 4},  // 12 千岛湖（中心湖区/岛群与环湖路）
        {27.6410, 117.9530, 16, 5, 4},  // 13 武夷山（天游峰/九曲溪核心区）
        {30.0085, 122.3885, 16, 5, 4},  // 14 普陀山（全岛步道与海岸线）
        {35.4245, 113.3685, 16, 5, 4},  // 15 云台山（红石峡/潭瀑峡核心区）
        {48.7080, 87.0120, 16, 5, 4},   // 16 喀纳斯（喀纳斯湖口/喀纳斯村核心区）
        {40.0400, 94.8060, 16, 5, 4},   // 17 莫高窟（石窟核心区）
        {37.2025, 112.1825, 17, 4, 3},  // 18 平遥古城
        {30.7460, 120.4830, 17, 4, 3},  // 19 乌镇
        {31.1160, 120.8465, 17, 4, 3},  // 20 周庄
        {27.7380, 100.7530, 16, 5, 4},  // 21 泸沽湖（里格半岛/湖岸观景路）
        {27.1160, 100.2460, 16, 5, 4},  // 22 玉龙雪山（蓝月谷/云杉坪/甘海子索道区）
        {27.8190, 99.7060, 16, 4, 3},   // 23 香格里拉
        {31.4660, 110.3960, 16, 5, 4},  // 24 神农架（官门山/木鱼核心景区）
        {28.3680, 121.0720, 16, 5, 4},  // 25 雁荡山（灵岩/大龙湫/灵峰核心区）
        {43.8900, 88.1260, 16, 6, 5},   // 26 天山天池（完整天池湖面与环湖步道）
        {36.5920, 100.4720, 15, 5, 4},  // 27 青海湖（二郎剑景区/151基地与湖面）
        {25.9918, 105.6660, 16, 5, 4},  // 28 黄果树（大瀑布核心景区）
        {24.9220, 110.5260, 16, 5, 4},  // 29 桂林漓江（兴坪漓江精华山水段）
        // ---- 30..99: kScenicExtra ----
        // 上海
        {31.2397, 121.4900, 16},  // 30 外滩
        {31.2270, 121.4920, 17},  // 31 豫园
        {31.2397, 121.4998, 16},  // 32 东方明珠
        {31.2303, 121.4757, 17},  // 33 上海博物馆
        {31.2086, 121.4686, 17},  // 34 田子坊
        {31.1090, 121.0570, 16},  // 35 朱家角古镇
        {31.2360, 121.4750, 17},  // 36 南京路步行街
        {31.2336, 121.5055, 16},  // 37 上海中心大厦
        // 南京
        {32.0644, 118.8483, 16},  // 38 中山陵
        {32.0211, 118.7892, 17},  // 39 夫子庙
        {32.0445, 118.7975, 17},  // 40 总统府
        {32.0745, 118.7975, 15, 5, 4},  // 41 玄武湖
        // 成都
        {30.6638, 104.0533, 17},  // 42 宽窄巷子
        {30.6462, 104.0480, 17},  // 43 武侯祠
        {30.6612, 104.0285, 16},  // 44 杜甫草堂
        {30.6458, 104.0505, 17},  // 45 锦里
        // 西安
        {34.3841, 109.2785, 16},  // 46 兵马俑
        {34.2198, 108.9593, 16},  // 47 大雁塔
        {34.3642, 109.2128, 16},  // 48 华清宫
        {34.2512, 108.9470, 16},  // 49 西安城墙
        // 武汉
        {30.5469, 114.2969, 16},  // 50 黄鹤楼
        {30.5535, 114.3980, 15, 5, 4},  // 51 东湖
        {30.5628, 114.3652, 16},  // 52 湖北省博物馆
        {30.5495, 114.2952, 17},  // 53 户部巷
        // 广州
        {23.1258, 113.2455, 17},  // 54 陈家祠
        {23.1088, 113.2422, 17},  // 55 沙面
        {23.1866, 113.2947, 16, 5, 4},  // 56 白云山
        {23.1092, 113.3191, 16},  // 57 广州塔
        // 深圳
        {22.5356, 113.9735, 16},  // 58 世界之窗
        {22.5416, 113.9739, 16},  // 59 欢乐谷
        {22.5968, 114.3065, 16},  // 60 大梅沙
        // 天津
        {39.1534, 117.1803, 16},  // 61 天津之眼
        {39.1155, 117.2035, 16},  // 62 五大道
        {39.1420, 117.1867, 17},  // 63 古文化街
        // 重庆
        {29.5625, 106.5785, 17},  // 64 洪崖洞
        {29.5785, 106.4508, 17},  // 65 磁器口
        {29.5572, 106.5772, 17},  // 66 解放碑
        // 长沙
        {28.1852, 112.9365, 16, 5, 4},  // 67 岳麓山
        {28.1945, 112.9615, 16},  // 68 橘子洲
        {28.2118, 112.9935, 16},  // 69 湖南省博物馆
        // 合肥
        {31.8568, 117.2948, 16},  // 70 包公园
        {31.8635, 117.2848, 17},  // 71 李鸿章故居
        {31.5395, 117.2248, 16},  // 72 三河古镇
        // 郑州
        {34.5071, 112.9357, 16},  // 73 少林寺
        {34.9535, 113.5045, 16, 5, 4},  // 74 黄河风景名胜区
        {34.7878, 113.6718, 16},  // 75 河南博物院
        // 兰州
        {36.0635, 103.8178, 16},  // 76 中山桥
        // 长春
        {43.9035, 125.3448, 16},  // 77 伪满皇宫
        {43.7828, 125.4583, 15, 5, 4},  // 78 净月潭
        // 哈尔滨
        {45.7735, 126.6185, 16},  // 79 中央大街
        {45.7702, 126.6268, 17},  // 80 圣索菲亚教堂
        {45.7928, 126.5978, 15, 5, 4},  // 81 太阳岛
        // 济南
        {36.6607, 117.0094, 17},  // 82 趵突泉
        {36.6745, 117.0248, 16},  // 83 大明湖
        {36.6388, 117.0328, 16, 5, 4},  // 84 千佛山
        // 沈阳
        {41.7962, 123.4552, 17},  // 85 沈阳故宫
        // 昆明
        {24.9560, 102.6580, 15, 5, 4},  // 86 滇池（海埂公园/湖岸）
        {24.8140, 103.3240, 16, 5, 4},  // 87 石林（大小石林核心步道区）
        {25.0525, 102.7035, 17, 4, 3},  // 88 翠湖
        // 南昌
        {28.6840, 115.8757, 16},  // 89 滕王阁
        {28.6805, 115.8878, 17},  // 90 八一起义纪念馆
        // 南宁
        {22.7833, 108.3833, 16, 5, 4},  // 91 青秀山
        {22.8112, 108.3522, 16},  // 92 南湖公园
        // 海口
        {20.0445, 110.3435, 17},  // 93 骑楼老街
        {20.0365, 110.2288, 16},  // 94 假日海滩
        // 福州
        {26.0857, 119.2920, 17},  // 95 三坊七巷
        {26.0628, 119.3878, 16, 5, 4},  // 96 鼓山
        // 贵阳
        {26.5718, 106.7188, 17},  // 97 甲秀楼
        {26.5978, 106.6915, 16, 5, 4},  // 98 黔灵山
        // 乌鲁木齐
        {43.7778, 87.6198, 17},   // 99 国际大巴扎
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
    if (scenic) {
        const int idx = (info.index >= 0 && info.index < 100) ? info.index : 0;
        return kScenicCoords[idx];
    }
    const int local = info.index - 100;
    const int baseIdx = local % 30;
    const int zoneRound = local / 30;
    SiteGeo g = kCampusCoords[baseIdx];
    if (zoneRound > 0) {
        // 同一高校多校区：围绕主校区做小范围偏移，避免完全重合
        g.lat += ((zoneRound % 3) - 1) * 0.0025;
        g.lon += ((zoneRound / 3) - 1) * 0.0030;
    }
    return g;
}

}  // namespace travel::ui
