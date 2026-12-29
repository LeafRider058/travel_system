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
        // 注：高德 style=8&ltype=2 在 z15 下会隐藏部分高山/岛屿步道，故高山/岛屿景区保持 z16
        // 并按卫星图实际疆域扩展网格至 7x5 ~ 10x8；大型湖泊与古城（z15/z16 路网完整）同样
        // 扩展至可容纳整个景区轮廓的尺寸，使平面图、路网图与卫星图完整对齐。
        {30.2430, 120.1430, 15, 8, 6},   // 0 西湖（完整湖面/白堤/苏堤/孤山/雷峰塔/灵隐周边景区）
        {30.1280, 118.1720, 16, 12, 10}, // 1 黄山（西海大峡谷/北海/始信峰/白鹅岭/云谷寺/光明顶/莲花峰/迎客松/天都峰完整核心景区）
        {39.9945, 116.2710, 16, 8, 6},   // 2 颐和园（万寿山/完整昆明湖/十七孔桥/西堤/苏州街）
        {36.2490, 117.1020, 16, 10, 8},  // 3 泰山（红门/中天门/十八盘/南天门/玉皇顶/碧霞祠完整核心区）
        {29.3256, 110.4342, 16, 10, 8},  // 4 张家界（武陵源袁家界/天子山/金鞭溪/十里画廊完整核心区）
        {33.1636, 103.8980, 16, 10, 8},  // 5 九寨沟（诺日朗中心枢纽及日则/则查洼/树正三沟完整精华段）
        {26.8721, 100.2345, 16, 6, 5},   // 6 丽江古城（完整古城街区与黑龙潭周边）
        {24.4475, 118.0622, 16, 6, 5},   // 7 鼓浪屿（完整鼓浪屿全岛海岸线与街巷）
        {42.0130, 128.0570, 15, 10, 8},  // 8 长白山（完整长白山天池火山口湖含南缘与北坡瀑布核心区）
        {29.2481, 117.8619, 16, 8, 6},   // 9 婺源（核心景区与周边村落路网）
        {29.5740, 103.3930, 16, 10, 8},  // 10 峨眉山（清音阁/万年寺/报国寺完整核心步道区）
        {34.4860, 110.0820, 16, 10, 8},  // 11 华山（东西南北中五峰及北峰索道完整环线步道区）
        {29.5960, 119.0180, 15, 10, 8},  // 12 千岛湖（完整中心湖区/岛群与环湖路）
        {27.6410, 117.9530, 16, 10, 8},  // 13 武夷山（天游峰/九曲溪/大红袍完整核心区）
        {30.0060, 122.3910, 16, 10, 8},  // 14 普陀山（普济寺/法雨寺/佛顶山/南海观音全岛核心）
        {35.4245, 113.3685, 16, 10, 8},  // 15 云台山（红石峡/潭瀑峡/泉瀑峡完整核心区）
        {48.7080, 87.0120, 16, 10, 8},   // 16 喀纳斯（喀纳斯湖口/神仙湾/喀纳斯村完整核心区）
        {40.0400, 94.8060, 16, 8, 6},    // 17 莫高窟（石窟核心区与周边河谷）
        {37.2025, 112.1825, 16, 6, 5},   // 18 平遥古城（完整明清古城墙、护城河与街巷）
        {30.7460, 120.4830, 16, 6, 5},   // 19 乌镇（完整西栅与东栅水乡景区）
        {31.1160, 120.8465, 16, 6, 5},   // 20 周庄（完整古镇水系与南湖周边）
        {27.7150, 100.7880, 15, 10, 8},  // 21 泸沽湖（完整泸沽湖湖面/里格半岛/大落水与环湖路）
        {27.1160, 100.2460, 16, 10, 8},  // 22 玉龙雪山（蓝月谷/云杉坪/甘海子完整索道与步道区）
        {27.8190, 99.7060, 16, 7, 5},    // 23 香格里拉（独克宗古城及周边景区）
        {31.4660, 110.3960, 16, 10, 8},  // 24 神农架（官门山/木鱼完整山地河谷景区）
        {28.3680, 121.0720, 16, 10, 8},  // 25 雁荡山（灵岩/大龙湫/灵峰完整核心景区）
        {43.8860, 88.1280, 16, 10, 8},   // 26 天山天池（100% 完整天池湖面与全部环湖山间步道）
        {36.5920, 100.4720, 15, 10, 8},  // 27 青海湖（完整二郎剑半岛/151基地与广阔湖面）
        {25.9918, 105.6660, 16, 10, 8},  // 28 黄果树（大瀑布/陡坡塘/天星桥完整核心景区）
        {24.9220, 110.5260, 16, 10, 8},  // 29 桂林漓江（兴坪漓江精华山水段与两岸步道）
        // ---- 30..99: kScenicExtra ----
        // 上海
        {31.2397, 121.4900, 16},  // 30 外滩
        {31.2270, 121.4920, 17},  // 31 豫园
        {31.2397, 121.4998, 16},  // 32 东方明珠
        {31.2303, 121.4757, 17},  // 33 上海博物馆
        {31.2086, 121.4686, 17},  // 34 田子坊
        {31.1090, 121.0570, 16, 5, 4},  // 35 朱家角古镇
        {31.2360, 121.4750, 17},  // 36 南京路步行街
        {31.2336, 121.5055, 16},  // 37 上海中心大厦
        // 南京
        {32.0600, 118.8460, 16, 9, 7},  // 38 中山陵（含音乐台/明孝陵/美龄宫完整核心区）
        {32.0211, 118.7892, 17},  // 39 夫子庙
        {32.0445, 118.7975, 17},  // 40 总统府
        {32.0745, 118.7975, 15, 6, 5},  // 41 玄武湖（完整五洲湖面与环湖城墙）
        // 成都
        {30.6638, 104.0533, 17},  // 42 宽窄巷子
        {30.6462, 104.0480, 17},  // 43 武侯祠
        {30.6612, 104.0285, 16},  // 44 杜甫草堂
        {30.6458, 104.0505, 17},  // 45 锦里
        // 西安
        {34.3841, 109.2785, 16, 6, 5},  // 46 兵马俑（博物院与丽山园完整景区）
        {34.2198, 108.9593, 16},  // 47 大雁塔
        {34.3642, 109.2128, 16, 6, 5},  // 48 华清宫（华清宫与骊山步道完整景区）
        {34.2580, 108.9470, 15, 6, 5},  // 49 西安城墙（完整明城墙矩形环线与护城河）
        // 武汉
        {30.5469, 114.2969, 16},  // 50 黄鹤楼
        {30.5535, 114.3980, 15, 10, 8},  // 51 东湖（完整听涛/磨山/东湖绿道湖区）
        {30.5628, 114.3652, 16},  // 52 湖北省博物馆
        {30.5495, 114.2952, 17},  // 53 户部巷
        // 广州
        {23.1258, 113.2455, 17},  // 54 陈家祠
        {23.1088, 113.2422, 17},  // 55 沙面
        {23.1866, 113.2947, 16, 10, 8},  // 56 白云山（完整山地核心步道区）
        {23.1092, 113.3191, 16},  // 57 广州塔
        // 深圳
        {22.5356, 113.9735, 16},  // 58 世界之窗
        {22.5416, 113.9739, 16},  // 59 欢乐谷
        {22.5968, 114.3065, 16, 6, 4},  // 60 大梅沙（完整海滨浴场与海湾步道）
        // 天津
        {39.1534, 117.1803, 16},  // 61 天津之眼
        {39.1155, 117.2035, 16},  // 62 五大道
        {39.1420, 117.1867, 17},  // 63 古文化街
        // 重庆
        {29.5625, 106.5785, 17},  // 64 洪崖洞
        {29.5785, 106.4508, 17},  // 65 磁器口
        {29.5572, 106.5772, 17},  // 66 解放碑
        // 长沙
        {28.1852, 112.9365, 16, 8, 6},  // 67 岳麓山（岳麓书院/爱晚亭/山顶完整景区）
        {28.1945, 112.9615, 15, 6, 5},  // 68 橘子洲（完整橘子洲全岛与湘江两岸）
        {28.2118, 112.9935, 16},  // 69 湖南省博物馆
        // 合肥
        {31.8568, 117.2948, 16},  // 70 包公园
        {31.8635, 117.2848, 17},  // 71 李鸿章故居
        {31.5395, 117.2248, 16, 5, 4},  // 72 三河古镇
        // 郑州
        {34.5071, 112.9357, 16, 8, 6},  // 73 少林寺（常住院/塔林/索道完整景区）
        {34.9535, 113.5045, 16, 7, 5},  // 74 黄河风景名胜区（完整沿黄山地景区）
        {34.7878, 113.6718, 16},  // 75 河南博物院
        // 兰州
        {36.0635, 103.8178, 16},  // 76 中山桥
        // 长春
        {43.9035, 125.3448, 16},  // 77 伪满皇宫
        {43.7828, 125.4583, 15, 8, 6},  // 78 净月潭（完整水库湖面与环潭森林公园）
        // 哈尔滨
        {45.7735, 126.6185, 16},  // 79 中央大街
        {45.7702, 126.6268, 17},  // 80 圣索菲亚教堂
        {45.7928, 126.5978, 15, 7, 5},  // 81 太阳岛（完整太阳岛与松花江岸）
        // 济南
        {36.6607, 117.0094, 17},  // 82 趵突泉
        {36.6745, 117.0248, 16, 6, 5},  // 83 大明湖（完整湖面与超然楼周边）
        {36.6388, 117.0328, 16, 7, 5},  // 84 千佛山（完整山地核心景区）
        // 沈阳
        {41.7962, 123.4552, 17},  // 85 沈阳故宫
        // 昆明
        {24.9560, 102.6580, 15, 10, 8},  // 86 滇池（海埂公园/西山龙门与广阔湖面）
        {24.8140, 103.3240, 16, 8, 6},  // 87 石林（完整大小石林核心步道区）
        {25.0525, 102.7035, 17, 4, 3},  // 88 翠湖
        // 南昌
        {28.6840, 115.8757, 16},  // 89 滕王阁
        {28.6805, 115.8878, 17},  // 90 八一起义纪念馆
        // 南宁
        {22.7833, 108.3833, 16, 8, 6},  // 91 青秀山（完整山地公园与龙象塔核心区）
        {22.8112, 108.3522, 16, 6, 5},  // 92 南湖公园（完整南湖湖面与环湖路）
        // 海口
        {20.0445, 110.3435, 17},  // 93 骑楼老街
        {20.0365, 110.2288, 16, 6, 4},  // 94 假日海滩（完整海滩带与滨海大道）
        // 福州
        {26.0857, 119.2920, 17},  // 95 三坊七巷
        {26.0628, 119.3878, 16, 8, 6},  // 96 鼓山（完整登山步道与涌泉寺核心区）
        // 贵阳
        {26.5718, 106.7188, 17},  // 97 甲秀楼
        {26.5978, 106.6915, 16, 8, 6},  // 98 黔灵山（完整黔灵湖与弘福寺山地景区）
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

int matchPresetSiteIndex(const QString& name,
                         const QString& region,
                         double wgsLat,
                         double wgsLon,
                         bool isCampus) {
    const QString k = name.trimmed();
    if (k.isEmpty()) return -1;
    const QString reg = region.trimmed();
    const bool hasGeo = (wgsLat > 15.0 && wgsLat < 55.0 && wgsLon > 70.0 && wgsLon < 140.0);

    auto haversineKm = [](double lat1, double lon1, double lat2, double lon2) -> double {
        constexpr double kR = 6371.0;
        const double dLat = (lat2 - lat1) * kPi / 180.0;
        const double dLon = (lon2 - lon1) * kPi / 180.0;
        const double a = std::sin(dLat * 0.5) * std::sin(dLat * 0.5) +
                         std::cos(lat1 * kPi / 180.0) * std::cos(lat2 * kPi / 180.0) *
                             std::sin(dLon * 0.5) * std::sin(dLon * 0.5);
        return 2.0 * kR * std::asin(std::min(1.0, std::sqrt(std::max(0.0, a))));
    };

    auto stripSuffix = [](QString s) -> QString {
        s = s.trimmed();
        static const QStringList kSuffixes = {
            QStringLiteral("国家5A级旅游景区"), QStringLiteral("风景名胜区"),
            QStringLiteral("国家地质公园"),     QStringLiteral("国家森林公园"),
            QStringLiteral("自然保护区"),       QStringLiteral("广播电视塔"),
            QStringLiteral("旅游景区"),         QStringLiteral("风景区"),
            QStringLiteral("博物院"),           QStringLiteral("林区"),
            QStringLiteral("瀑布"),             QStringLiteral("山脉"),
            QStringLiteral("古镇"),             QStringLiteral("镇"),
            QStringLiteral("湖")};
        for (const QString& suf : kSuffixes) {
            if (s.size() > suf.size() + 1 && s.endsWith(suf)) {
                s.chop(suf.size());
                break;
            }
        }
        return s.trimmed();
    };

    const QString kCore = stripSuffix(k);
    int bestExactIdx = -1;
    double bestExactDist = 1e9;
    int bestSubIdx = -1;
    double bestSubDist = 1e9;

    const int total = ts::Dataset::siteCount();
    for (int i = 0; i < total; ++i) {
        const ts::SiteInfo info = ts::Dataset::siteInfo(i);
        const bool siteIsCampus = (info.kind == ts::SiteKind::Campus);
        if (siteIsCampus != isCampus) continue;

        const QString sName = QString::fromStdString(info.name);
        const QString sReg = QString::fromStdString(info.region);
        const QString sCore = stripSuffix(sName);

        const SiteGeo geo = siteGeoFor(info);
        const double distKm = hasGeo ? haversineKm(wgsLat, wgsLon, geo.lat, geo.lon) : 0.0;
        const bool regionOk = reg.isEmpty() ||
                              reg.contains(sReg, Qt::CaseInsensitive) ||
                              sReg.contains(reg, Qt::CaseInsensitive);

        const bool exactName = (sName.compare(k, Qt::CaseInsensitive) == 0);
        const bool exactCore = (!kCore.isEmpty() && sCore.compare(kCore, Qt::CaseInsensitive) == 0);
        if (exactName || exactCore) {
            const bool geoOk = hasGeo ? (distKm <= 120.0) : regionOk;
            if (geoOk) {
                const double rankDist = distKm - (exactName ? 5.0 : 0.0);
                if (bestExactIdx < 0 || rankDist < bestExactDist) {
                    bestExactIdx = i;
                    bestExactDist = rankDist;
                }
            }
            continue;
        }

        if (k.size() >= 2 && sName.size() >= 2 &&
            (sName.contains(k, Qt::CaseInsensitive) || k.contains(sName, Qt::CaseInsensitive) ||
             (kCore.size() >= 2 && sCore.size() >= 2 &&
              (sCore.contains(kCore, Qt::CaseInsensitive) ||
               kCore.contains(sCore, Qt::CaseInsensitive))))) {
            // 子串匹配必须有地理距离校验（<= 90km），避免「北京故宫->沈阳故宫」「瘦西湖->西湖」
            // 「九华山->华山」「上海欢乐谷->深圳欢乐谷」等跨城误匹配；同时「青海湖」「神农架林区」
            // 「长白山脉」「漓江」「天池」「九寨沟风景名胜区」均能精准命中对应预置景区。
            const bool geoOk = hasGeo ? (distKm <= 90.0) : regionOk;
            if (geoOk && (bestSubIdx < 0 || distKm < bestSubDist)) {
                bestSubIdx = i;
                bestSubDist = distKm;
            }
        }
    }
    return (bestExactIdx >= 0) ? bestExactIdx : bestSubIdx;
}

}  // namespace travel::ui
