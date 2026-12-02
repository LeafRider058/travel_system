// src/ui/map_view.cpp
// 高德真实平面图 / 真实卫星图瓦片底图 + 实时路况路网叠加 + 发光导航路径
#include "map_view.h"

#include <QBrush>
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
#include <QShowEvent>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <string>

namespace {

constexpr int kNodeRole = 0;
constexpr double kPi = 3.14159265358979323846;

QPointF mapPoint(double x, double y) { return QPointF(x, -y); }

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
    double lat;
    double lon;
    int zoom;
};

// 全部 30 个真实景区与 30 所真实高校的准确 GCJ-02 中心坐标
GeoCenter lookupRealSiteGeo(const ts::SiteInfo& info) {
    static const GeoCenter kScenicCoords[30] = {
        {30.2517, 120.1486, 15},  // 0 西湖
        {30.1325, 118.1695, 15},  // 1 黄山
        {39.9999, 116.2755, 15},  // 2 颐和园
        {36.2561, 117.1008, 15},  // 3 泰山
        {29.3256, 110.4342, 15},  // 4 张家界
        {33.2000, 103.9170, 15},  // 5 九寨沟
        {26.8721, 100.2345, 16},  // 6 丽江古城
        {24.4475, 118.0672, 16},  // 7 鼓浪屿
        {42.0061, 128.0558, 14},  // 8 长白山
        {29.2481, 117.8619, 15},  // 9 婺源
        {29.5205, 103.3370, 15},  // 10 峨眉山
        {34.4793, 110.0890, 15},  // 11 华山
        {29.6050, 119.0420, 14},  // 12 千岛湖
        {27.6410, 117.9530, 15},  // 13 武夷山
        {30.0085, 122.3885, 15},  // 14 普陀山
        {35.4245, 113.3685, 15},  // 15 云台山
        {48.7070, 87.0120, 14},   // 16 喀纳斯
        {40.0360, 94.8090, 15},   // 17 莫高窟
        {37.2025, 112.1825, 16},  // 18 平遥古城
        {30.7460, 120.4875, 16},  // 19 乌镇
        {31.1160, 120.8510, 16},  // 20 周庄
        {27.7050, 100.7850, 14},  // 21 泸沽湖
        {27.0990, 100.1760, 14},  // 22 玉龙雪山
        {27.8190, 99.7060, 15},   // 23 香格里拉
        {31.4820, 110.3510, 14},  // 24 神农架
        {28.3740, 121.0840, 15},  // 25 雁荡山
        {43.8860, 88.1340, 15},   // 26 天山天池
        {36.8900, 100.1900, 13},  // 27 青海湖
        {25.9918, 105.6660, 16},  // 28 黄果树
        {25.2740, 110.2960, 15},  // 29 桂林漓江
    };

    static const GeoCenter kCampusCoords[30] = {
        {39.9929, 116.3109, 16},  // 0 北京大学
        {40.0005, 116.3267, 16},  // 1 清华大学
        {39.9616, 116.3583, 16},  // 2 北京邮电大学
        {31.2989, 121.5015, 16},  // 3 复旦大学
        {31.0256, 121.4368, 16},  // 4 上海交通大学
        {30.3025, 120.0865, 16},  // 5 浙江大学
        {32.0566, 118.7785, 16},  // 6 南京大学
        {30.5363, 114.3643, 16},  // 7 武汉大学
        {23.0968, 113.2985, 16},  // 8 中山大学
        {24.4375, 118.0972, 16},  // 9 厦门大学
        {30.6305, 104.0840, 16},  // 10 四川大学
        {34.2465, 108.9835, 16},  // 11 西安交通大学
        {45.7432, 126.6326, 16},  // 12 哈尔滨工业大学
        {30.5135, 114.4138, 16},  // 13 华中科技大学
        {31.2830, 121.5018, 16},  // 14 同济大学
        {39.1030, 117.1670, 16},  // 15 南开大学
        {39.1095, 117.1665, 16},  // 16 天津大学
        {36.6750, 117.0585, 16},  // 17 山东大学
        {43.8220, 125.2760, 16},  // 18 吉林大学
        {28.1800, 112.9440, 16},  // 19 湖南大学
        {29.5665, 106.4635, 16},  // 20 重庆大学
        {36.0465, 103.8580, 16},  // 21 兰州大学
        {34.8170, 113.5355, 16},  // 22 郑州大学
        {31.3075, 120.6425, 16},  // 23 苏州大学
        {22.5335, 113.9365, 16},  // 24 深圳大学
        {39.9815, 116.3475, 16},  // 25 北京航空航天大学
        {39.9595, 116.3160, 16},  // 26 北京理工大学
        {39.9705, 116.3135, 16},  // 27 中国人民大学
        {31.8385, 117.2695, 16},  // 28 中国科学技术大学
        {32.0580, 118.7950, 16},  // 29 东南大学
    };

    const bool scenic = info.index < 100;
    const int local = scenic ? info.index : (info.index - 100);
    const int baseIdx = local % 30;
    const int zoneRound = local / 30;
    GeoCenter g = scenic ? kScenicCoords[baseIdx] : kCampusCoords[baseIdx];
    // 不同分片微移经纬度，让每个分片都呈现相邻的真实地图区域
    if (zoneRound > 0) {
        g.lat += ((zoneRound % 3) - 1) * 0.0035;
        g.lon += ((zoneRound / 3) - 1) * 0.0040;
    }
    return g;
}

void latLonToTileXY(double lat, double lon, int zoom, int& tx, int& ty) {
    const double n = std::pow(2.0, zoom);
    tx = static_cast<int>(std::floor((lon + 180.0) / 360.0 * n));
    const double rad = lat * kPi / 180.0;
    ty = static_cast<int>(
        std::floor((1.0 - std::log(std::tan(rad) + 1.0 / std::cos(rad)) / kPi) / 2.0 * n));
}

}  // namespace

MapView::MapView(QWidget* parent) : QGraphicsView(parent) {
    scene_ = new QGraphicsScene(this);
    net_ = new QNetworkAccessManager(this);
    setScene(scene_);
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setRenderHint(QPainter::SmoothPixmapTransform, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    setBackgroundBrush(QColor(236, 241, 236));
    setMinimumSize(620, 520);
}

void MapView::setService(const ts::RouteService* service) {
    service_ = service;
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

void MapView::rebuild() {
    ++tileGen_;
    pendingTiles_ = 0;
    loadedTiles_ = 0;
    scene_->clear();
    tileItems_.clear();
    selectionItems_.clear();
    pathItems_.clear();
    roadItems_.clear();
    roadCasingItems_.clear();
    if (service_ == nullptr) return;

    const ts::DirectedGraph& g = service_->graph();
    minX_ = 1e18;
    minY_ = 1e18;
    maxX_ = -1e18;
    maxY_ = -1e18;
    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        if (n.x < minX_) minX_ = n.x;
        if (n.y < minY_) minY_ = n.y;
        if (n.x > maxX_) maxX_ = n.x;
        if (n.y > maxY_) maxY_ = n.y;
    }

    const double w = std::max(100.0, maxX_ - minX_);
    const double h = std::max(100.0, maxY_ - minY_);
    const double sideH = std::max(w, h) * 1.24;
    const double sideW = sideH * 1.4;  // 7:5 宽屏比例，铺满右侧地图视口
    const double cx = (minX_ + maxX_) * 0.5;
    const double cy = -(minY_ + maxY_) * 0.5;
    mapBounds_ = QRectF(cx - sideW * 0.5, cy - sideH * 0.5, sideW, sideH);

    if (layerMode_ == MapLayerMode::Schematic) {
        setBackgroundBrush(QColor(242, 245, 240));
        drawBackdrop();
        emit tileStatusChanged(QStringLiteral("纯矢量路网底图"));
    } else {
        setBackgroundBrush(layerMode_ == MapLayerMode::AmapSatellite ? QColor(20, 28, 36)
                                                                     : QColor(235, 239, 235));
        loadRealMapTiles();
    }

    drawRoads();
    drawNodes();
    drawSelection();
    scene_->setSceneRect(mapBounds_);
    needsFit_ = true;
    fitAll();
}

void MapView::drawBackdrop() {
    QPainterPath basePatch;
    basePatch.addRoundedRect(mapBounds_, 18, 18);
    auto* baseItem = scene_->addPath(basePatch, QPen(QColor(214, 224, 214), 1.5),
                                     QBrush(QColor(246, 248, 244)));
    baseItem->setZValue(-10);

    auto addGreenPatch = [&](double rx, double ry, double rw, double rh, double rad) {
        QPainterPath p;
        p.addRoundedRect(mapBounds_.left() + mapBounds_.width() * rx,
                         mapBounds_.top() + mapBounds_.height() * ry,
                         mapBounds_.width() * rw,
                         mapBounds_.height() * rh, rad, rad);
        auto* item = scene_->addPath(p, QPen(QColor(198, 228, 198), 1.0),
                                     QBrush(QColor(221, 240, 220, 210)));
        item->setZValue(-9);
    };
    addGreenPatch(0.05, 0.06, 0.32, 0.26, 22);
    addGreenPatch(0.62, 0.07, 0.31, 0.24, 22);
    addGreenPatch(0.06, 0.66, 0.28, 0.26, 22);
    addGreenPatch(0.58, 0.68, 0.34, 0.24, 22);
}

void MapView::loadRealMapTiles() {
    const GeoCenter geo = lookupRealSiteGeo(service_->site());
    int centerX = 0;
    int centerY = 0;
    latLonToTileXY(geo.lat, geo.lon, geo.zoom, centerX, centerY);

    constexpr int kGridX = 7;  // 7x5 宽屏瓦片拼接（1792x1280 高清真实地图）
    constexpr int kGridY = 5;
    constexpr int kHalfX = kGridX / 2;
    constexpr int kHalfY = kGridY / 2;
    const double cellW = mapBounds_.width() / kGridX;
    const double cellH = mapBounds_.height() / kGridY;
    const int gen = tileGen_;

    QDir().mkpath(QStringLiteral("cache/tiles"));

    const bool isSat = (layerMode_ == MapLayerMode::AmapSatellite);
    pendingTiles_ = isSat ? (kGridX * kGridY * 2) : (kGridX * kGridY);
    loadedTiles_ = 0;
    emit tileStatusChanged(isSat ? QStringLiteral("正在加载高德真实卫星图...")
                                 : QStringLiteral("正在加载高德真实平面图..."));

    for (int dy = -kHalfY; dy <= kHalfY; ++dy) {
        for (int dx = -kHalfX; dx <= kHalfX; ++dx) {
            const int tx = centerX + dx;
            const int ty = centerY + dy;
            const int gx = dx + kHalfX;
            const int gy = dy + kHalfY;
            const QPointF cellPos(mapBounds_.left() + gx * cellW, mapBounds_.top() + gy * cellH);
            const int serverIdx = ((tx + ty) & 3) + 1;

            if (!isSat) {
                auto* item = new QGraphicsPixmapItem();
                item->setPos(cellPos);
                item->setScale(cellW / 256.0);
                item->setZValue(-10);
                scene_->addItem(item);
                tileItems_.append(item);

                const QString url = QStringLiteral(
                                        "https://webrd0%1.is.autonavi.com/appmaptile?"
                                        "lang=zh_cn&size=1&scale=1&style=8&x=%2&y=%3&z=%4")
                                        .arg(serverIdx).arg(tx).arg(ty).arg(geo.zoom);
                fetchSingleTile(QStringLiteral("amap2d"), url, tx, ty, geo.zoom, item, gen);
            } else {
                // 底图：真实卫星影像（style=6）
                auto* satItem = new QGraphicsPixmapItem();
                satItem->setPos(cellPos);
                satItem->setScale(cellW / 256.0);
                satItem->setZValue(-10);
                scene_->addItem(satItem);
                tileItems_.append(satItem);

                const QString satUrl = QStringLiteral(
                                           "https://webst0%1.is.autonavi.com/appmaptile?"
                                           "style=6&x=%2&y=%3&z=%4")
                                           .arg(serverIdx).arg(tx).arg(ty).arg(geo.zoom);
                fetchSingleTile(QStringLiteral("amapsat"), satUrl, tx, ty, geo.zoom, satItem, gen);

                // 叠加层：真实道路与中文地名标注（style=8）
                auto* lblItem = new QGraphicsPixmapItem();
                lblItem->setPos(cellPos);
                lblItem->setScale(cellW / 256.0);
                lblItem->setZValue(-9);
                scene_->addItem(lblItem);
                tileItems_.append(lblItem);

                const QString lblUrl = QStringLiteral(
                                           "https://webst0%1.is.autonavi.com/appmaptile?"
                                           "style=8&x=%2&y=%3&z=%4")
                                           .arg(serverIdx).arg(tx).arg(ty).arg(geo.zoom);
                fetchSingleTile(QStringLiteral("amaplbl"), lblUrl, tx, ty, geo.zoom, lblItem, gen);
            }
        }
    }
}

void MapView::fetchSingleTile(const QString& layerKey,
                              const QString& url,
                              int tx,
                              int ty,
                              int zoom,
                              QGraphicsPixmapItem* targetItem,
                              int gen) {
    const QString cacheFile = QStringLiteral("cache/tiles/%1_%2_%3_%4.png")
                                  .arg(layerKey).arg(zoom).arg(tx).arg(ty);

    auto markDone = [this, gen]() {
        if (gen != tileGen_) return;
        ++loadedTiles_;
        if (loadedTiles_ >= pendingTiles_) {
            const QString modeName = (layerMode_ == MapLayerMode::AmapSatellite)
                                         ? QStringLiteral("高德真实卫星图 + 路网标注（已就绪）")
                                         : QStringLiteral("高德真实平面图（已就绪）");
            emit tileStatusChanged(modeName);
        }
    };

    if (QFile::exists(cacheFile)) {
        QPixmap pix(cacheFile);
        if (!pix.isNull()) {
            targetItem->setPixmap(pix);
            markDone();
            return;
        }
    }

    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cacheFile, targetItem, gen, markDone]() {
        if (gen == tileGen_ && reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            QPixmap pix;
            if (pix.loadFromData(data)) {
                targetItem->setPixmap(pix);
                QFile out(cacheFile);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(data);
                }
            }
        }
        reply->deleteLater();
        markDone();
    });
}

QColor MapView::roadColor(double congestion) const {
    const int alpha = (layerMode_ == MapLayerMode::Schematic) ? 245 : 190;
    if (congestion >= 0.72) {
        return QColor(34, 197, 94, alpha);   // 翡翠畅通绿
    }
    if (congestion >= 0.45) {
        return QColor(245, 158, 11, alpha);  // 琥珀缓行橙
    }
    return QColor(239, 68, 68, alpha);       // 珊瑚拥堵红
}

void MapView::drawRoads() {
    const ts::DirectedGraph& g = service_->graph();
    const bool realMap = (layerMode_ != MapLayerMode::Schematic);
    for (int e = 0; e < g.edgeCount(); ++e) {
        const auto& edge = g.edge(e);
        const auto& a = g.node(edge.u);
        const auto& b = g.node(edge.v);
        const QLineF seg(mapPoint(a.x, a.y), mapPoint(b.x, b.y));
        const bool mainRoad = (edge.mask & ts::kModeShuttle) != 0;

        QPen casingPen(realMap ? QColor(255, 255, 255, 150)
                               : (mainRoad ? QColor(255, 255, 255) : QColor(226, 232, 240)));
        casingPen.setWidthF(mainRoad ? (realMap ? 5.6 : 8.2) : (realMap ? 3.6 : 5.0));
        casingPen.setCapStyle(Qt::RoundCap);
        auto* casing = scene_->addLine(seg, casingPen);
        casing->setZValue(-2);
        casing->setVisible(showRoadOverlay_);
        roadCasingItems_.append(casing);

        QPen fillPen(roadColor(g.congestion(e, clock_)));
        fillPen.setWidthF(mainRoad ? (realMap ? 3.2 : 4.8) : (realMap ? 1.9 : 2.6));
        fillPen.setCapStyle(Qt::RoundCap);
        auto* item = scene_->addLine(seg, fillPen);
        item->setZValue(0);
        item->setVisible(showRoadOverlay_);
        roadItems_.append(item);
    }
}

void MapView::drawNodes() {
    const ts::DirectedGraph& g = service_->graph();
    const QFont labelFont(QStringLiteral("Microsoft YaHei UI"), 7, QFont::DemiBold);
    const QFontMetricsF fm(labelFont);

    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        const QPointF p = mapPoint(n.x, n.y);
        QColor fill(148, 163, 184);
        double radius = 2.6;
        switch (n.kind) {
            case ts::NodeKind::Attraction: fill = QColor(249, 115, 22); radius = 6.2; break;
            case ts::NodeKind::Teaching: fill = QColor(37, 99, 235); radius = 6.0; break;
            case ts::NodeKind::Dormitory: fill = QColor(139, 92, 246); radius = 5.2; break;
            case ts::NodeKind::Office: fill = QColor(14, 165, 233); radius = 5.2; break;
            case ts::NodeKind::Library: fill = QColor(29, 78, 216); radius = 6.0; break;
            case ts::NodeKind::Facility: fill = QColor(234, 179, 8); radius = 4.2; break;
            default: fill = QColor(180, 188, 200); radius = 2.2; break;
        }

        if (n.kind != ts::NodeKind::Intersection && n.kind != ts::NodeKind::Facility) {
            auto* pad = scene_->addEllipse(p.x() - radius - 2.5, p.y() - radius - 2.5,
                                           (radius + 2.5) * 2, (radius + 2.5) * 2,
                                           Qt::NoPen, QBrush(QColor(fill.red(), fill.green(), fill.blue(), 60)));
            pad->setZValue(1);
        }

        auto* dot = scene_->addEllipse(p.x() - radius, p.y() - radius, radius * 2, radius * 2,
                                       QPen(QColor(255, 255, 255), 1.8), QBrush(fill));
        dot->setZValue(2);
        dot->setData(kNodeRole, i);
        dot->setToolTip(QString::fromStdString(n.name));

        const bool wantLabel =
            (n.kind != ts::NodeKind::Intersection) &&
            (n.kind != ts::NodeKind::Facility || showFacilityLabels_);
        if (wantLabel) {
            const QString text = QString::fromStdString(n.name);
            const QRectF tr = fm.boundingRect(text);
            const QPointF pos(p.x() + radius + 4.0, p.y() - tr.height() * 0.55);

            QPainterPath pill;
            pill.addRoundedRect(pos.x() - 4.0, pos.y() - 1.5, tr.width() + 8.0, tr.height() + 3.0, 4.5, 4.5);
            auto* bg = scene_->addPath(pill, QPen(QColor(15, 23, 42, 90), 0.8),
                                       QBrush(QColor(255, 255, 255, 238)));
            bg->setZValue(3);
            bg->setData(kNodeRole, i);

            auto* label = scene_->addSimpleText(text, labelFont);
            label->setBrush(QColor(15, 23, 42));
            label->setPos(pos);
            label->setZValue(3.5);
            label->setData(kNodeRole, i);
        }
    }
}

void MapView::drawSelection() {
    for (QGraphicsItem* item : selectionItems_) {
        scene_->removeItem(item);
        delete item;
    }
    selectionItems_.clear();
    if (service_ == nullptr) return;
    const ts::DirectedGraph& g = service_->graph();

    auto addPin = [&](const QPointF& p, const QColor& color, const QString& badgeText) {
        auto* shadow = scene_->addEllipse(p.x() - 7, p.y() - 3, 14, 6, Qt::NoPen,
                                          QBrush(QColor(15, 23, 42, 95)));
        shadow->setZValue(6.8);
        selectionItems_.append(shadow);

        auto* pin = scene_->addPath(makePinPath(11.5), QPen(QColor(255, 255, 255), 2.2),
                                    QBrush(color));
        pin->setPos(p);
        pin->setZValue(7.0);
        selectionItems_.append(pin);

        QFont f(QStringLiteral("Microsoft YaHei UI"), 8, QFont::Bold);
        auto* txt = scene_->addSimpleText(badgeText, f);
        txt->setBrush(QColor(255, 255, 255));
        const QRectF br = txt->boundingRect();
        txt->setPos(p.x() - br.width() * 0.5, p.y() - 16.5 - br.height() * 0.5);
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

    QPainterPath pp;
    const auto& first = g.node(path[0]);
    pp.moveTo(mapPoint(first.x, first.y));
    for (int i = 1; i < path.size(); ++i) {
        const auto& n = g.node(path[i]);
        pp.lineTo(mapPoint(n.x, n.y));
    }

    auto* halo = scene_->addPath(pp, QPen(haloColor, 14.0, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    halo->setZValue(4.5);
    pathItems_.append(halo);

    auto* border = scene_->addPath(pp, QPen(QColor(255, 255, 255, 245), 8.6, Qt::SolidLine,
                                            Qt::RoundCap, Qt::RoundJoin));
    border->setZValue(4.8);
    pathItems_.append(border);

    auto* core = scene_->addPath(pp, QPen(coreColor, 5.6, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    core->setZValue(5.0);
    pathItems_.append(core);

    for (int i = 0; i + 1 < path.size(); ++i) {
        const QPointF a = mapPoint(g.node(path[i]).x, g.node(path[i]).y);
        const QPointF b = mapPoint(g.node(path[i + 1]).x, g.node(path[i + 1]).y);
        const double dx = b.x() - a.x();
        const double dy = b.y() - a.y();
        const double len = std::hypot(dx, dy);
        if (len < 22.0) continue;

        const QPointF mid((a.x() + b.x()) * 0.5, (a.y() + b.y()) * 0.5);
        const double ux = dx / len;
        const double uy = dy / len;
        const double px = -uy;
        const double py = ux;

        QPainterPath chevron;
        chevron.moveTo(mid.x() - ux * 3.2 + px * 2.8, mid.y() - uy * 3.2 + py * 2.8);
        chevron.lineTo(mid.x() + ux * 2.6, mid.y() + uy * 2.6);
        chevron.lineTo(mid.x() - ux * 3.2 - px * 2.8, mid.y() - uy * 3.2 - py * 2.8);

        auto* arrow = scene_->addPath(chevron, QPen(QColor(255, 255, 255, 240), 1.8,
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
    rebuild();
}

void MapView::fitAll() {
    if (scene_ == nullptr || scene_->items().isEmpty()) return;
    if (viewport()->width() < 50 || viewport()->height() < 50) return;
    fitInView(scene_->sceneRect(), Qt::KeepAspectRatio);
    needsFit_ = false;
}

void MapView::zoomIn() {
    needsFit_ = false;
    scale(1.22, 1.22);
}

void MapView::zoomOut() {
    needsFit_ = false;
    scale(1.0 / 1.22, 1.0 / 1.22);
}

void MapView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    if (needsFit_) fitAll();
}

void MapView::showEvent(QShowEvent* event) {
    QGraphicsView::showEvent(event);
    if (needsFit_) fitAll();
}

void MapView::wheelEvent(QWheelEvent* event) {
    const double factor = event->angleDelta().y() > 0 ? 1.18 : 1.0 / 1.18;
    needsFit_ = false;
    scale(factor, factor);
    event->accept();
}

void MapView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && service_ != nullptr) {
        const QPointF scenePos = mapToScene(event->pos());
        const QList<QGraphicsItem*> hits = scene_->items(scenePos);
        for (QGraphicsItem* item : hits) {
            const QVariant v = item->data(kNodeRole);
            if (v.isValid()) {
                emit nodeClicked(v.toInt());
                if (!(event->modifiers() & Qt::ShiftModifier)) {
                    event->accept();
                    return;
                }
            }
        }
    }
    QGraphicsView::mousePressEvent(event);
}
