// src/ui/map_view.cpp
// 高德真实平面图 / 卫星图 + 精确 WGS-84->GCJ-02 火星坐标纠偏 + 高德纯路网骨架 1:1 贴路渲染
#include "map_view.h"

#include <QBrush>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsEllipseItem>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <string>

namespace {

constexpr int kNodeRole = 0;
constexpr double kPi = 3.14159265358979323846;
constexpr int kGridX = 4;  // 4x3 紧凑高清真实视口（1024x768）
constexpr int kGridY = 3;

QPointF mapPoint(double x, double y) { return QPointF(x, -y); }

// 精确中国国测局坐标系纠偏：WGS-84 -> GCJ-02（高德/腾讯地图底图标准，精度 < 2 米）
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

QPainterPath makePinPath(double radius) {
    QPainterPath p;
    const double cy = -radius * 1.45;
    p.moveTo(0, 0);
    p.cubicTo(-radius * 0.95, -radius * 0.65, -radius, cy + radius * 0.35, -radius, cy);
    p.arcTo(-radius, cy - radius, radius * 2.0, radius * 2.0, 180.0, -180.0);
    p.cubicTo(radius, cy + radius * 0.35, radius * 0.95, -radius * 0.65, 0, 0);
    p.closeSubpath();
    return p;
}

struct GeoCenter {
    double lat;  // 统一存标准 WGS-84，加载时自动精确转 GCJ-02 对齐高德瓦片
    double lon;
    int zoom;
};

GeoCenter lookupRealSiteGeo(const ts::SiteInfo& info) {
    static const GeoCenter kScenicCoords[30] = {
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

    static const GeoCenter kCampusCoords[30] = {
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
    GeoCenter g = scenic ? kScenicCoords[baseIdx] : kCampusCoords[baseIdx];
    if (zoneRound > 0) {
        g.lat += ((zoneRound % 3) - 1) * 0.0025;
        g.lon += ((zoneRound / 3) - 1) * 0.0030;
    }
    return g;
}

}  // namespace

MapView::MapView(QWidget* parent) : QGraphicsView(parent) {
    scene_ = new QGraphicsScene(this);
    net_ = new QNetworkAccessManager(this);
    setScene(scene_);
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setRenderHint(QPainter::SmoothPixmapTransform, true);
    // 不用 ScrollHandDrag：它会在按下瞬间就开始平移，和「点击选点」抢手势。
    // 改为 NoDrag + 自己实现平移，按下不判点，拖动超过阈值才平移，抬起才决定是否选点。
    setDragMode(QGraphicsView::NoDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setBackgroundBrush(QColor(236, 241, 236));
    setMinimumSize(620, 520);
    viewport()->setCursor(Qt::OpenHandCursor);
}

void MapView::setService(const ts::RouteService* service) {
    service_ = service;
    customGeoActive_ = false;
    extractedKey_ = -1;
    rebuild();
}

void MapView::setCustomGeoTarget(const QString& name,
                                 double lat,
                                 double lon,
                                 bool isCampus,
                                 bool isWgs84) {
    customGeoActive_ = true;
    customGeoName_ = name;
    if (isWgs84) {
        wgs84ToGcj02(lat, lon, customGcjLat_, customGcjLon_);
    } else {
        customGcjLat_ = lat;
        customGcjLon_ = lon;
    }
    customGeoZoom_ = isCampus ? 17 : 16;
    ++customExtractCounter_;
    extractedKey_ = -1;
    rebuild();
}

void MapView::clearCustomGeoTarget() {
    if (!customGeoActive_) return;
    customGeoActive_ = false;
    customGeoName_.clear();
    extractedKey_ = -1;
    rebuild();
}

void MapView::setLayerMode(MapLayerMode mode) {
    if (layerMode_ == mode) return;
    layerMode_ = mode;
    rebuild();
}

void MapView::setRoadOverlayVisible(bool visible) {
    if (showRoadOverlay_ == visible) return;
    showRoadOverlay_ = visible;
    for (QGraphicsItem* it : roadItems_) it->setVisible(visible);
    for (QGraphicsItem* it : roadCasingItems_) it->setVisible(visible);
}

void MapView::clearGraphItems() {
    auto removeList = [this](QList<QGraphicsItem*>& list) {
        for (QGraphicsItem* it : list) {
            scene_->removeItem(it);
            delete it;
        }
        list.clear();
    };
    removeList(roadItems_);
    removeList(roadCasingItems_);
    removeList(nodeItems_);
    removeList(focusItems_);
    removeList(selectionItems_);
    removeList(pathItems_);
}

void MapView::redrawGraphOverlay() {
    if (service_ == nullptr) return;
    clearGraphItems();
    drawRoads();
    drawNodes();
    drawFocusLandmark();
    drawSelection();
}

void MapView::rebuild() {
    ++tileGen_;
    pendingTiles_ = 0;
    loadedTiles_ = 0;
    scene_->clear();
    tileItems_.clear();
    nodeItems_.clear();
    focusItems_.clear();
    selectionItems_.clear();
    pathItems_.clear();
    roadItems_.clear();
    roadCasingItems_.clear();
    if (service_ == nullptr) return;

    double gcjLat = 0.0;
    double gcjLon = 0.0;
    int zoom = 16;
    if (customGeoActive_) {
        gcjLat = customGcjLat_;
        gcjLon = customGcjLon_;
        zoom = customGeoZoom_;
    } else {
        const GeoCenter raw = lookupRealSiteGeo(service_->site());
        wgs84ToGcj02(raw.lat, raw.lon, gcjLat, gcjLon);
        zoom = raw.zoom;
    }

    metersPerPx_ = 156543.03392 * std::cos(gcjLat * kPi / 180.0) / std::pow(2.0, zoom);

    const double worldW = kGridX * 256.0 * metersPerPx_;
    const double worldH = kGridY * 256.0 * metersPerPx_;
    mapBounds_ = QRectF(0.0, 0.0, worldW, worldH);

    // 精确亚瓦片定位：计算目标景点的准确像素坐标，确保景区/地标始终落在视野正中央！
    double fracX = 0.0, fracY = 0.0;
    latLonToFracTileXY(gcjLat, gcjLon, zoom, fracX, fracY);
    const int startX = static_cast<int>(std::floor(fracX - kGridX * 0.5 + 0.5));
    const int startY = static_cast<int>(std::floor(fracY - kGridY * 0.5 + 0.5));
    focusScenePos_ = QPointF((fracX - startX) * 256.0 * metersPerPx_,
                             (fracY - startY) * 256.0 * metersPerPx_);
    hasFocusPos_ = true;

    if (layerMode_ == MapLayerMode::Schematic) {
        setBackgroundBrush(QColor(242, 245, 240));
        drawBackdrop();
        emit tileStatusChanged(QStringLiteral("纯矢量路网模式"));
    } else {
        setBackgroundBrush(layerMode_ == MapLayerMode::AmapSatellite ? QColor(20, 28, 36)
                                                                     : QColor(235, 239, 235));
        loadRealMapTiles();
    }

    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
    if (layerMode_ == MapLayerMode::Schematic || extractedKey_ == curKey) {
        drawRoads();
        drawNodes();
        drawFocusLandmark();
        drawSelection();
    } else {
        drawFocusLandmark();
    }
    scene_->setSceneRect(mapBounds_);
    userZoomed_ = false;
    fitAll();
}

void MapView::drawBackdrop() {
    QPainterPath basePatch;
    basePatch.addRoundedRect(mapBounds_, 12, 12);
    auto* baseItem = scene_->addPath(basePatch, QPen(QColor(214, 224, 214), 1.5),
                                     QBrush(QColor(246, 248, 244)));
    baseItem->setZValue(-10);
}

void MapView::loadRealMapTiles() {
    double gcjLat = 0.0;
    double gcjLon = 0.0;
    int zoom = 16;
    if (customGeoActive_) {
        gcjLat = customGcjLat_;
        gcjLon = customGcjLon_;
        zoom = customGeoZoom_;
    } else {
        const GeoCenter raw = lookupRealSiteGeo(service_->site());
        wgs84ToGcj02(raw.lat, raw.lon, gcjLat, gcjLon);
        zoom = raw.zoom;
    }

    double fracX = 0.0, fracY = 0.0;
    latLonToFracTileXY(gcjLat, gcjLon, zoom, fracX, fracY);
    const int startX = static_cast<int>(std::floor(fracX - kGridX * 0.5 + 0.5));
    const int startY = static_cast<int>(std::floor(fracY - kGridY * 0.5 + 0.5));

    const double cellW = 256.0 * metersPerPx_;
    const double cellH = 256.0 * metersPerPx_;
    const int gen = tileGen_;
    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
    const bool needExtract = (extractedKey_ != curKey);

    if (needExtract) {
        stitchedRoadImage_ = QImage(kGridX * 256, kGridY * 256, QImage::Format_ARGB32);
        stitchedRoadImage_.fill(Qt::transparent);
        stitchedRoadDone_ = 0;
        stitchedRoadTotal_ = kGridX * kGridY;
    }

    QDir().mkpath(QStringLiteral("cache/tiles"));

    const bool isSat = (layerMode_ == MapLayerMode::AmapSatellite);
    pendingTiles_ = isSat ? (kGridX * kGridY * 2) : (kGridX * kGridY);
    if (needExtract) {
        pendingTiles_ += kGridX * kGridY;
    }
    loadedTiles_ = 0;
    const QString targetTag = customGeoActive_ ? customGeoName_ : QString::fromStdString(service_->site().name);
    emit tileStatusChanged(isSat ? QStringLiteral("正在定位「%1」高德卫星图与真实路网...").arg(targetTag)
                                 : QStringLiteral("正在定位「%1」高德平面图与真实路网...").arg(targetTag));

    for (int gy = 0; gy < kGridY; ++gy) {
        for (int gx = 0; gx < kGridX; ++gx) {
            const int tx = startX + gx;
            const int ty = startY + gy;
            const QPointF cellPos(gx * cellW, gy * cellH);
            const int serverIdx = ((tx + ty) & 3) + 1;

            if (!isSat) {
                auto* item = new QGraphicsPixmapItem();
                item->setPos(cellPos);
                item->setScale(metersPerPx_);
                item->setZValue(-10);
                scene_->addItem(item);
                tileItems_.append(item);

                const QString url2d = QStringLiteral(
                                          "https://webrd0%1.is.autonavi.com/appmaptile?"
                                          "lang=zh_cn&size=1&scale=1&style=8&x=%2&y=%3&z=%4")
                                          .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amap2d"), url2d, tx, ty, zoom, gx, gy,
                                false, item, gen);
            } else {
                auto* satItem = new QGraphicsPixmapItem();
                satItem->setPos(cellPos);
                satItem->setScale(metersPerPx_);
                satItem->setZValue(-10);
                scene_->addItem(satItem);
                tileItems_.append(satItem);

                const QString satUrl = QStringLiteral(
                                           "https://webst0%1.is.autonavi.com/appmaptile?"
                                           "style=6&x=%2&y=%3&z=%4")
                                           .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amapsat"), satUrl, tx, ty, zoom, gx, gy,
                                false, satItem, gen);

                auto* lblItem = new QGraphicsPixmapItem();
                lblItem->setPos(cellPos);
                lblItem->setScale(metersPerPx_);
                lblItem->setZValue(-9);
                scene_->addItem(lblItem);
                tileItems_.append(lblItem);

                const QString lblUrl = QStringLiteral(
                                           "https://webst0%1.is.autonavi.com/appmaptile?"
                                           "style=8&x=%2&y=%3&z=%4")
                                           .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amaplbl"), lblUrl, tx, ty, zoom, gx, gy,
                                false, lblItem, gen);
            }

            if (needExtract) {
                const QString roadUrl = QStringLiteral(
                                            "https://webst0%1.is.autonavi.com/appmaptile?"
                                            "style=8&ltype=2&x=%2&y=%3&z=%4")
                                            .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amaproad"), roadUrl, tx, ty, zoom, gx, gy,
                                true, nullptr, gen);
            }
        }
    }
}

void MapView::fetchSingleTile(const QString& layerKey,
                              const QString& url,
                              int tx,
                              int ty,
                              int zoom,
                              int gx,
                              int gy,
                              bool feedExtractor,
                              QGraphicsPixmapItem* targetItem,
                              int gen) {
    const QString cacheFile = QStringLiteral("cache/tiles/%1_%2_%3_%4.png")
                                  .arg(layerKey).arg(zoom).arg(tx).arg(ty);

    auto handleImage = [this, gx, gy, feedExtractor, targetItem, gen](const QImage& img) {
        if (gen != tileGen_) return;
        if (!img.isNull()) {
            if (targetItem != nullptr) {
                targetItem->setPixmap(QPixmap::fromImage(img));
            }
            if (feedExtractor) {
                QPainter painter(&stitchedRoadImage_);
                painter.drawImage(gx * 256, gy * 256, img);
                painter.end();
                ++stitchedRoadDone_;
                if (stitchedRoadDone_ >= stitchedRoadTotal_ && service_ != nullptr) {
                    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
                    extractedKey_ = curKey;
                    emit roadLayerStitched(stitchedRoadImage_, metersPerPx_, service_->siteIndex());
                }
            }
        } else if (feedExtractor) {
            ++stitchedRoadDone_;
            if (stitchedRoadDone_ >= stitchedRoadTotal_ && service_ != nullptr) {
                const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
                extractedKey_ = curKey;
                emit roadLayerStitched(stitchedRoadImage_, metersPerPx_, service_->siteIndex());
            }
        }
        ++loadedTiles_;
        if (loadedTiles_ >= pendingTiles_) {
            const QString targetTag = customGeoActive_ ? customGeoName_ : QString::fromStdString(service_->site().name);
            const QString modeName = (layerMode_ == MapLayerMode::AmapSatellite)
                                         ? QStringLiteral("「%1」高德卫星图 · GCJ-02 精准定位").arg(targetTag)
                                         : QStringLiteral("「%1」高德平面图 · GCJ-02 精准定位").arg(targetTag);
            emit tileStatusChanged(modeName);
        }
    };

    if (QFile::exists(cacheFile)) {
        QImage img(cacheFile);
        if (!img.isNull()) {
            handleImage(img);
            return;
        }
    }

    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, cacheFile, handleImage]() {
        QImage img;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            if (img.loadFromData(data)) {
                QFile out(cacheFile);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(data);
                }
            }
        }
        reply->deleteLater();
        handleImage(img);
    });
}

QColor MapView::roadColor(double congestion) const {
    const int alpha = (layerMode_ == MapLayerMode::Schematic) ? 245 : 155;
    if (congestion >= 0.72) {
        return QColor(34, 197, 94, alpha);
    }
    if (congestion >= 0.45) {
        return QColor(245, 158, 11, alpha);
    }
    return QColor(239, 68, 68, alpha);
}

void MapView::drawRoads() {
    const ts::DirectedGraph& g = service_->graph();
    const bool realMap = (layerMode_ != MapLayerMode::Schematic);
    const double s = std::max(0.75, metersPerPx_ * 0.85);

    for (int e = 0; e < g.edgeCount(); ++e) {
        const auto& edge = g.edge(e);
        const auto& a = g.node(edge.u);
        const auto& b = g.node(edge.v);
        const QLineF seg(mapPoint(a.x, a.y), mapPoint(b.x, b.y));
        const bool mainRoad = (edge.mask & ts::kModeShuttle) != 0;

        if (!realMap) {
            QPen casingPen(mainRoad ? QColor(255, 255, 255) : QColor(226, 232, 240));
            casingPen.setWidthF((mainRoad ? 5.2 : 3.2) * s);
            casingPen.setCapStyle(Qt::RoundCap);
            auto* casing = scene_->addLine(seg, casingPen);
            casing->setZValue(-2);
            casing->setVisible(showRoadOverlay_);
            roadCasingItems_.append(casing);
        }

        QPen fillPen(roadColor(g.congestion(e, clock_)));
        fillPen.setWidthF((mainRoad ? 2.5 : 1.5) * s);
        fillPen.setCapStyle(Qt::RoundCap);
        auto* item = scene_->addLine(seg, fillPen);
        item->setZValue(0);
        item->setVisible(showRoadOverlay_);
        roadItems_.append(item);
    }
}

void MapView::drawNodes() {
    const ts::DirectedGraph& g = service_->graph();
    const double s = std::max(0.75, metersPerPx_ * 0.9);
    const QFont labelFont(QStringLiteral("Microsoft YaHei UI"), std::max(7, static_cast<int>(7.2 * s)), QFont::DemiBold);
    const QFontMetricsF fm(labelFont);

    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        if (n.kind == ts::NodeKind::Intersection) continue;
        if (n.kind == ts::NodeKind::Facility && !showFacilityLabels_) continue;

        const QPointF p = mapPoint(n.x, n.y);
        QColor fill(249, 115, 22);
        double radius = 5.6 * s;
        switch (n.kind) {
            case ts::NodeKind::Attraction: fill = QColor(249, 115, 22); radius = 5.8 * s; break;
            case ts::NodeKind::Teaching: fill = QColor(37, 99, 235); radius = 5.6 * s; break;
            case ts::NodeKind::Library: fill = QColor(29, 78, 216); radius = 5.8 * s; break;
            case ts::NodeKind::Facility: fill = QColor(234, 179, 8); radius = 4.2 * s; break;
            default: fill = QColor(14, 165, 233); radius = 5.0 * s; break;
        }

        auto* pad = scene_->addEllipse(p.x() - radius - 2.2 * s, p.y() - radius - 2.2 * s,
                                       (radius + 2.2 * s) * 2, (radius + 2.2 * s) * 2,
                                       Qt::NoPen, QBrush(QColor(fill.red(), fill.green(), fill.blue(), 70)));
        pad->setZValue(1);
        nodeItems_.append(pad);

        auto* dot = scene_->addEllipse(p.x() - radius, p.y() - radius, radius * 2, radius * 2,
                                       QPen(QColor(255, 255, 255), 1.6 * s), QBrush(fill));
        dot->setZValue(2);
        dot->setData(kNodeRole, i);
        dot->setToolTip(QString::fromStdString(n.name));
        nodeItems_.append(dot);

        const QString text = QString::fromStdString(n.name);
        // 若与顶部醒目的红色星标目标景点重合，仅保留可点击节点圆点，避免文字叠压
        if (hasFocusPos_ &&
            std::hypot(p.x() - focusScenePos_.x(), p.y() - focusScenePos_.y()) < 58.0 * s) {
            continue;
        }
        const QRectF tr = fm.boundingRect(text);
        const QPointF pos(p.x() + radius + 3.5 * s, p.y() - tr.height() * 0.55);

        QPainterPath pill;
        pill.addRoundedRect(pos.x() - 3.5 * s, pos.y() - 1.5 * s,
                            tr.width() + 7.0 * s, tr.height() + 3.0 * s, 4.0 * s, 4.0 * s);
        auto* bg = scene_->addPath(pill, QPen(QColor(15, 23, 42, 85), 0.7 * s),
                                   QBrush(QColor(255, 255, 255, 236)));
        bg->setZValue(3);
        bg->setData(kNodeRole, i);
        nodeItems_.append(bg);

        auto* label = scene_->addSimpleText(text, labelFont);
        label->setBrush(QColor(15, 23, 42));
        label->setPos(pos);
        label->setZValue(3.5);
        label->setData(kNodeRole, i);
        nodeItems_.append(label);
    }
}

void MapView::drawFocusLandmark() {
    for (QGraphicsItem* it : focusItems_) {
        scene_->removeItem(it);
        delete it;
    }
    focusItems_.clear();
    if (!hasFocusPos_ || service_ == nullptr) return;

    const QString labelText = customGeoActive_
                                  ? (QStringLiteral("★ ") + customGeoName_)
                                  : (QStringLiteral("★ ") + QString::fromStdString(service_->site().name));
    const double s = std::max(0.85, metersPerPx_ * 0.95);
    const QPointF p = focusScenePos_;

    // 醒目的高德目标景点发光定位圆环
    auto* outerRing = scene_->addEllipse(p.x() - 18 * s, p.y() - 18 * s, 36 * s, 36 * s,
                                         QPen(QColor(245, 158, 11, 210), 2.0 * s),
                                         QBrush(QColor(245, 158, 11, 45)));
    outerRing->setZValue(6.0);
    focusItems_.append(outerRing);

    auto* pin = scene_->addPath(makePinPath(13.5 * s), QPen(QColor(255, 255, 255), 2.4 * s),
                                QBrush(QColor(220, 38, 38)));
    pin->setPos(p);
    pin->setZValue(8.0);
    focusItems_.append(pin);

    QFont starFont(QStringLiteral("Microsoft YaHei UI"), std::max(9, static_cast<int>(9.5 * s)), QFont::Bold);
    auto* star = scene_->addSimpleText(QStringLiteral("★"), starFont);
    star->setBrush(QColor(254, 240, 138));
    const QRectF sr = star->boundingRect();
    star->setPos(p.x() - sr.width() * 0.5, p.y() - 19.5 * s - sr.height() * 0.5);
    star->setZValue(8.2);
    focusItems_.append(star);

    // 醒目深红底白字地标铭牌
    QFont badgeFont(QStringLiteral("Microsoft YaHei UI"), std::max(9, static_cast<int>(9.2 * s)), QFont::Bold);
    QFontMetricsF fm(badgeFont);
    const QRectF tr = fm.boundingRect(labelText);
    const QPointF bPos(p.x() - tr.width() * 0.5, p.y() + 10.0 * s);

    QPainterPath pill;
    pill.addRoundedRect(bPos.x() - 8.0 * s, bPos.y() - 3.0 * s,
                        tr.width() + 16.0 * s, tr.height() + 6.0 * s, 6.0 * s, 6.0 * s);
    auto* bg = scene_->addPath(pill, QPen(QColor(255, 255, 255, 240), 1.8 * s),
                               QBrush(QColor(185, 28, 28, 238)));
    bg->setZValue(8.1);
    focusItems_.append(bg);

    auto* lbl = scene_->addSimpleText(labelText, badgeFont);
    lbl->setBrush(QColor(255, 255, 255));
    lbl->setPos(bPos);
    lbl->setZValue(8.3);
    focusItems_.append(lbl);
}

void MapView::drawSelection() {
    for (QGraphicsItem* item : selectionItems_) {
        scene_->removeItem(item);
        delete item;
    }
    selectionItems_.clear();
    if (service_ == nullptr) return;
    const ts::DirectedGraph& g = service_->graph();
    const double s = std::max(0.8, metersPerPx_ * 0.9);

    auto addPin = [&](const QPointF& p, const QColor& color, const QString& badgeText) {
        auto* shadow = scene_->addEllipse(p.x() - 7 * s, p.y() - 3 * s, 14 * s, 6 * s, Qt::NoPen,
                                          QBrush(QColor(15, 23, 42, 95)));
        shadow->setZValue(6.8);
        selectionItems_.append(shadow);

        auto* pin = scene_->addPath(makePinPath(12.0 * s), QPen(QColor(255, 255, 255), 2.2 * s),
                                    QBrush(color));
        pin->setPos(p);
        pin->setZValue(7.0);
        selectionItems_.append(pin);

        QFont f(QStringLiteral("Microsoft YaHei UI"), std::max(8, static_cast<int>(8.5 * s)), QFont::Bold);
        auto* txt = scene_->addSimpleText(badgeText, f);
        txt->setBrush(QColor(255, 255, 255));
        const QRectF br = txt->boundingRect();
        txt->setPos(p.x() - br.width() * 0.5, p.y() - 17.5 * s - br.height() * 0.5);
        txt->setZValue(7.2);
        selectionItems_.append(txt);
    };

    if (start_ >= 0 && start_ < g.nodeCount()) {
        const auto& n = g.node(start_);
        addPin(mapPoint(n.x, n.y), QColor(16, 185, 129), QStringLiteral("起"));
    }
    for (int i = 0; i < targets_.size(); ++i) {
        const ts::NodeId id = targets_[i];
        if (id < 0 || id >= g.nodeCount()) continue;
        const auto& n = g.node(id);
        const QString lbl = (targets_.size() == 1) ? QStringLiteral("终") : QString::number(i + 1);
        addPin(mapPoint(n.x, n.y), QColor(239, 68, 68), lbl);
    }
}

void MapView::clearOverlay() {
    for (QGraphicsItem* item : pathItems_) {
        scene_->removeItem(item);
        delete item;
    }
    pathItems_.clear();
}

void MapView::drawRouteRibbon(const ts::ArrayList<ts::NodeId>& path,
                              const QColor& coreColor,
                              const QColor& haloColor) {
    clearOverlay();
    if (path.size() < 2 || service_ == nullptr) return;
    const ts::DirectedGraph& g = service_->graph();
    const double s = std::max(0.8, metersPerPx_ * 0.9);

    QPainterPath pp;
    const auto& first = g.node(path[0]);
    pp.moveTo(mapPoint(first.x, first.y));
    for (int i = 1; i < path.size(); ++i) {
        const auto& n = g.node(path[i]);
        pp.lineTo(mapPoint(n.x, n.y));
    }

    auto* halo = scene_->addPath(pp, QPen(haloColor, 13.0 * s, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    halo->setZValue(4.5);
    pathItems_.append(halo);

    auto* border = scene_->addPath(pp, QPen(QColor(255, 255, 255, 245), 8.2 * s, Qt::SolidLine,
                                            Qt::RoundCap, Qt::RoundJoin));
    border->setZValue(4.8);
    pathItems_.append(border);

    auto* core = scene_->addPath(pp, QPen(coreColor, 5.2 * s, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    core->setZValue(5.0);
    pathItems_.append(core);

    double accDist = 0.0;
    const double arrowStep = 45.0 * s;
    for (int i = 0; i + 1 < path.size(); ++i) {
        const QPointF a = mapPoint(g.node(path[i]).x, g.node(path[i]).y);
        const QPointF b = mapPoint(g.node(path[i + 1]).x, g.node(path[i + 1]).y);
        const double dx = b.x() - a.x();
        const double dy = b.y() - a.y();
        const double len = std::hypot(dx, dy);
        accDist += len;
        if (len < 8.0 * s || accDist < arrowStep) continue;
        accDist = 0.0;

        const QPointF mid((a.x() + b.x()) * 0.5, (a.y() + b.y()) * 0.5);
        const double ux = dx / len;
        const double uy = dy / len;
        const double px = -uy;
        const double py = ux;

        QPainterPath chevron;
        chevron.moveTo(mid.x() - ux * 3.0 * s + px * 2.6 * s, mid.y() - uy * 3.0 * s + py * 2.6 * s);
        chevron.lineTo(mid.x() + ux * 2.5 * s, mid.y() + uy * 2.5 * s);
        chevron.lineTo(mid.x() - ux * 3.0 * s - px * 2.6 * s, mid.y() - uy * 3.0 * s - py * 2.6 * s);

        auto* arrow = scene_->addPath(chevron, QPen(QColor(255, 255, 255, 240), 1.8 * s,
                                                    Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        arrow->setZValue(5.5);
        pathItems_.append(arrow);
    }
}

void MapView::showSinglePath(const ts::ArrayList<ts::NodeId>& path) {
    drawRouteRibbon(path, QColor(22, 119, 255), QColor(22, 119, 255, 85));
}

void MapView::showRoundTripPath(const ts::ArrayList<ts::NodeId>& path) {
    drawRouteRibbon(path, QColor(124, 58, 237), QColor(124, 58, 237, 85));
}

void MapView::setStart(ts::NodeId node) {
    start_ = node;
    drawSelection();
}

void MapView::setTargets(const ts::ArrayList<ts::NodeId>& targets) {
    targets_ = targets;
    drawSelection();
}

void MapView::updateCongestion(double clockSeconds) {
    clock_ = clockSeconds;
    const ts::DirectedGraph& g = service_->graph();
    const int n = std::min<int>(g.edgeCount(), static_cast<int>(roadItems_.size()));
    for (int e = 0; e < n; ++e) {
        if (auto* line = qgraphicsitem_cast<QGraphicsLineItem*>(roadItems_.at(e))) {
            QPen pen = line->pen();
            pen.setColor(roadColor(g.congestion(e, clock_)));
            line->setPen(pen);
        }
    }
}

void MapView::setFacilityLabelsVisible(bool visible) {
    if (showFacilityLabels_ == visible) return;
    showFacilityLabels_ = visible;
    redrawGraphOverlay();
}

void MapView::fitAll() {
    if (scene_ == nullptr || mapBounds_.isEmpty()) return;
    if (viewport()->width() < 50 || viewport()->height() < 50) return;
    resetTransform();
    fitInView(mapBounds_, Qt::KeepAspectRatioByExpanding);
    centerOn(hasFocusPos_ ? focusScenePos_ : mapBounds_.center());
    userZoomed_ = false;
}

void MapView::zoomIn() {
    userZoomed_ = true;
    scale(1.22, 1.22);
}

void MapView::zoomOut() {
    userZoomed_ = true;
    scale(1.0 / 1.22, 1.0 / 1.22);
}

void MapView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    if (!userZoomed_) fitAll();
}

void MapView::showEvent(QShowEvent* event) {
    QGraphicsView::showEvent(event);
    if (!userZoomed_) fitAll();
}

void MapView::wheelEvent(QWheelEvent* event) {
    const double factor = event->angleDelta().y() > 0 ? 1.18 : 1.0 / 1.18;
    userZoomed_ = true;
    scale(factor, factor);
    event->accept();
}

void MapView::updateViewportCursor() {
    if (panning_) {
        viewport()->setCursor(Qt::ClosedHandCursor);
    } else if (pickMode_ != 0) {
        viewport()->setCursor(Qt::CrossCursor);
    } else {
        viewport()->setCursor(Qt::OpenHandCursor);
    }
}

void MapView::setPickMode(int mode) {
    pickMode_ = mode;
    updateViewportCursor();
}

int MapView::hitTestNode(const QPoint& viewportPos) const {
    if (service_ == nullptr || scene_ == nullptr) return ts::kInvalidNode;
    const QPointF scenePos = mapToScene(viewportPos);
    const QList<QGraphicsItem*> hits = scene_->items(scenePos);
    for (QGraphicsItem* item : hits) {
        const QVariant v = item->data(kNodeRole);
        if (v.isValid()) return v.toInt();
    }
    const ts::DirectedGraph& g = service_->graph();
    // 拾取模式下放宽吸附半径，点到路口附近也能选中
    double bestDist = (pickMode_ != 0 ? 60.0 : 28.0) * metersPerPx_;
    int bestNode = ts::kInvalidNode;
    for (int i = 0; i < g.nodeCount(); ++i) {
        const QPointF np = mapPoint(g.node(i).x, g.node(i).y);
        const double d = std::hypot(np.x() - scenePos.x(), np.y() - scenePos.y());
        if (d < bestDist) {
            bestDist = d;
            bestNode = i;
        }
    }
    return bestNode;
}

void MapView::mousePressEvent(QMouseEvent* event) {
    // 左键/中键按下：只记录起点，先不判定「点了哪个点」，避免拖动时误选
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        pressPos_ = event->pos();
        lastPanPos_ = event->pos();
        panning_ = false;
        leftPressed_ = (event->button() == Qt::LeftButton);
        pressedNode_ = leftPressed_ ? hitTestNode(event->pos()) : ts::kInvalidNode;
        updateViewportCursor();
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

void MapView::mouseMoveEvent(QMouseEvent* event) {
    if ((event->buttons() & (Qt::LeftButton | Qt::MiddleButton)) == 0) {
        QGraphicsView::mouseMoveEvent(event);
        return;
    }
    if (!panning_) {
        // 超过 6px 抖动才算拖动，小于阈值仍视为点击
        if ((event->pos() - pressPos_).manhattanLength() < 6) {
            event->accept();
            return;
        }
        panning_ = true;
        updateViewportCursor();
    }
    const QPoint delta = event->pos() - lastPanPos_;
    lastPanPos_ = event->pos();
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
    event->accept();
}

void MapView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        // 只有「按下和抬起都在同一个点附近、且期间没平移」才算一次选点
        const bool isClick = leftPressed_ && !panning_ &&
                             (event->pos() - pressPos_).manhattanLength() < 6;
        if (isClick && pressedNode_ >= 0 && !(event->modifiers() & Qt::ShiftModifier)) {
            emit nodeClicked(pressedNode_);
        }
        panning_ = false;
        pressedNode_ = ts::kInvalidNode;
        leftPressed_ = false;
        updateViewportCursor();
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}
