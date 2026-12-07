// src/ui/nearby_map_widget.cpp
#include "nearby_map_widget.h"

#include "map_tiles.h"

#include <QDir>
#include <QFile>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QUrl>
#include <QtMath>
#include <cmath>

namespace travel::ui {

namespace {
constexpr double kPadding = 16.0;
constexpr int kZoomMin = 13;
constexpr int kZoomMax = 18;

QString formatMeters(double m) {
    if (m >= 1000.0) return QStringLiteral("%1 km").arg(m / 1000.0, 0, 'f', 2);
    return QStringLiteral("%1 m").arg(m, 0, 'f', 0);
}

// 取一个「好看」的比例尺长度：20 / 50 / 100 / 200 / 500 / 1000 米
double niceBarMeters(double raw) {
    const double steps[] = {20, 50, 100, 200, 500, 1000, 2000};
    for (double s : steps) {
        if (raw <= s) return s;
    }
    return 2000;
}

const char* kModeBtnStyle =
    "QPushButton { background: rgba(255,255,255,0.88); border:1px solid #cbd5e1;"
    " border-radius:9px; font-size:11px; padding:1px 8px; color:#334155; }"
    "QPushButton:hover { background:#ffffff; border-color:#94a3b8; }"
    "QPushButton:checked { background:#0f172a; color:#ffffff; border-color:#0f172a; }";
}  // namespace

NearbyMapWidget::NearbyMapWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(210);
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);

    net_ = new QNetworkAccessManager(this);

    auto makeBtn = [this](const QString& text) {
        auto* b = new QPushButton(text, this);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedSize(44, 22);
        b->setStyleSheet(QString::fromLatin1(kModeBtnStyle));
        return b;
    };
    satBtn_ = makeBtn(QStringLiteral("实景"));
    vecBtn_ = makeBtn(QStringLiteral("平面"));
    connect(satBtn_, &QPushButton::clicked, this, [this]() { setSatellite(true); });
    connect(vecBtn_, &QPushButton::clicked, this, [this]() { setSatellite(false); });
    refreshModeButtons();
    layoutModeButtons();
}

void NearbyMapWidget::setGeoAnchor(double wgsLat, double wgsLon) {
    if (wgsLat == 0.0 && wgsLon == 0.0) {
        hasGeo_ = false;
        update();
        return;
    }
    hasGeo_ = true;
    wgs84ToGcj02(wgsLat, wgsLon, gcjLat_, gcjLon_);
    // 换站点/换层级后需要重新取一轮瓦片
    requiredKeys_.clear();
    counted_.clear();
    tileOk_ = 0;
    tileFailed_ = 0;
    tileTotal_ = 0;
    tilesUsable_ = false;
    tilesFellBack_ = false;
    update();
}

void NearbyMapWidget::setScene(const ts::DirectedGraph* graph,
                               ts::NodeId center,
                               const QString& centerName,
                               double radiusMeters) {
    graph_ = graph;
    center_ = center;
    centerName_ = centerName;
    radius_ = radiusMeters > 1.0 ? radiusMeters : 600.0;
    if (graph_ != nullptr && center_ >= 0 && center_ < graph_->nodeCount()) {
        centerX_ = graph_->node(center_).x;
        centerY_ = graph_->node(center_).y;
    }
    requiredKeys_.clear();
    tilesFellBack_ = false;
    update();
}

void NearbyMapWidget::setPoints(const QVector<Point>& points) {
    points_ = points;
    pointScreen_.clear();
    highlight_ = -1;
    hover_ = -1;
    requiredKeys_.clear();  // 视野会随设施分布变化，重新算瓦片
    update();
}

void NearbyMapWidget::clearAll() {
    graph_ = nullptr;
    points_.clear();
    pointScreen_.clear();
    highlight_ = -1;
    hover_ = -1;
    update();
}

void NearbyMapWidget::setSatellite(bool on) {
    if (satellite_ == on) {
        refreshModeButtons();
        return;
    }
    satellite_ = on;
    requiredKeys_.clear();
    counted_.clear();
    tileOk_ = 0;
    tileFailed_ = 0;
    tileTotal_ = 0;
    tilesUsable_ = false;
    tilesFellBack_ = false;
    refreshModeButtons();
    update();
}

void NearbyMapWidget::setHighlightIndex(int index) {
    if (highlight_ == index) return;
    highlight_ = (index >= 0 && index < points_.size()) ? index : -1;
    update();
}

void NearbyMapWidget::refreshModeButtons() {
    if (satBtn_ == nullptr || vecBtn_ == nullptr) return;
    satBtn_->setChecked(satellite_);
    vecBtn_->setChecked(!satellite_);
}

void NearbyMapWidget::layoutModeButtons() {
    if (satBtn_ == nullptr || vecBtn_ == nullptr) return;
    const int top = 9;
    const int right = width() - 10;
    vecBtn_->move(right - vecBtn_->width(), top);
    satBtn_->move(right - vecBtn_->width() - satBtn_->width() - 4, top);
}

void NearbyMapWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutModeButtons();
}

QColor NearbyMapWidget::colorFor(const QString& category) {
    if (category.contains(QStringLiteral("洗手间")) || category.contains(QStringLiteral("卫生间"))) {
        return QColor("#0ea5e9");
    }
    if (category.contains(QStringLiteral("饭")) || category.contains(QStringLiteral("食堂")) ||
        category.contains(QStringLiteral("餐饮")) || category.contains(QStringLiteral("咖啡"))) {
        return QColor("#ef4444");
    }
    if (category.contains(QStringLiteral("超市")) || category.contains(QStringLiteral("商店")) ||
        category.contains(QStringLiteral("购物"))) {
        return QColor("#f59e0b");
    }
    if (category.contains(QStringLiteral("图书馆")) || category.contains(QStringLiteral("书店"))) {
        return QColor("#6366f1");
    }
    if (category.contains(QStringLiteral("医务")) || category.contains(QStringLiteral("医院")) ||
        category.contains(QStringLiteral("药店"))) {
        return QColor("#10b981");
    }
    if (category.contains(QStringLiteral("停车"))) {
        return QColor("#64748b");
    }
    if (category.contains(QStringLiteral("快递")) || category.contains(QStringLiteral("银行"))) {
        return QColor("#0d9488");
    }
    return QColor("#8b5cf6");
}

void NearbyMapWidget::chooseZoom(double availHalf) {
    // 选「最细但不超出视野」的高德层级：mpp 越小越清晰，但 halfExtent 会撑出边框
    // 1.2 的系数让内容尽量铺满画布：按 halfExtent(=extent*1.25) 折算，
    // 相当于最远设施刚好贴到边框附近，而不是缩在中间一小块
    const double needMpp = halfExtent_ / (qMax(availHalf, 10.0) * 1.2);
    int z = kZoomMax;
    while (z > kZoomMin && metersPerPixel(gcjLat_, z) < needMpp) --z;
    zoom_ = z;
    mpp_ = metersPerPixel(gcjLat_, z);
}

void NearbyMapWidget::updateTransform() {
    // 按「实际有内容的范围」自适应缩放：校园路网往往只有几百米见方，
    // 若死按 600m 半径铺满，街道会缩成一小团看不清
    double extent = 0.0;
    if (graph_ != nullptr && center_ >= 0 && center_ < graph_->nodeCount()) {
        const ts::DirectedGraph::NodeInfo& c = graph_->node(center_);
        // 优先按「命中的设施」定视野，点位才能散开；没有结果时退回半径内的路网范围
        for (int i = 0; i < points_.size(); ++i) {
            if (points_[i].nodeId < 0 || points_[i].nodeId >= graph_->nodeCount()) continue;
            const ts::DirectedGraph::NodeInfo& n = graph_->node(points_[i].nodeId);
            extent = qMax(extent, qMax(std::abs(n.x - c.x), std::abs(n.y - c.y)));
        }
        if (extent < 1.0) {
            const double limit = radius_ * 1.05;
            for (int i = 0; i < graph_->nodeCount(); ++i) {
                const ts::DirectedGraph::NodeInfo& n = graph_->node(i);
                const double dx = std::abs(n.x - c.x);
                const double dy = std::abs(n.y - c.y);
                if (dx <= limit && dy <= limit) extent = qMax(extent, qMax(dx, dy) * 0.75);
            }
        }
    }
    // 至少给一点余量，避免最远的点贴边
    halfExtent_ = qBound(50.0, extent * 1.25, radius_ * 1.15);

    const double availW = qMax(60.0, width() - 2.0 * kPadding);
    const double availH = qMax(60.0, height() - 2.0 * kPadding);
    const double availHalf = qMin(availW, availH) / 2.0;
    centerScreen_ = QPointF(width() / 2.0, height() / 2.0);

    if (hasGeo_) {
        chooseZoom(availHalf);
        // 优先 1:1 贴瓦片（最清晰）；若 18 级仍不够细才放大瓦片，保证设施不跑出边框
        scale_ = qMax(1.0 / mpp_, availHalf / qMax(halfExtent_, 10.0));
        if (scale_ < 1.0 / mpp_ * 0.999) scale_ = 1.0 / mpp_;
    } else {
        scale_ = availHalf / qMax(halfExtent_, 10.0);
    }
}

QPointF NearbyMapWidget::toScreen(double wx, double wy) const {
    return QPointF(centerScreen_.x() + (wx - centerX_) * scale_,
                   centerScreen_.y() - (wy - centerY_) * scale_);
}

int NearbyMapWidget::hitTest(const QPointF& pos) const {
    for (int i = 0; i < pointScreen_.size(); ++i) {
        const QPointF d = pointScreen_[i] - pos;
        if (d.x() * d.x() + d.y() * d.y() <= 144.0) return i;  // 12px 内
    }
    return -1;
}

// ---------------------------------------------------------------- 实景瓦片

void NearbyMapWidget::ensureTiles() {
    if (!hasGeo_ || width() < 40 || height() < 40) return;

    const double tilePx = 256.0 * mpp_ * scale_;  // 一块瓦片在屏幕上的边长
    if (tilePx <= 1.0) return;

    double fx = 0.0, fy = 0.0;
    latLonToFracTileXY(gcjLat_, gcjLon_, zoom_, fx, fy);

    const double txMinD = fx + (0.0 - centerScreen_.x()) / tilePx;
    const double txMaxD = fx + (width() - centerScreen_.x()) / tilePx;
    const double tyMinD = fy + (0.0 - centerScreen_.y()) / tilePx;
    const double tyMaxD = fy + (height() - centerScreen_.y()) / tilePx;
    const int tx0 = static_cast<int>(std::floor(txMinD));
    const int tx1 = static_cast<int>(std::floor(txMaxD));
    const int ty0 = static_cast<int>(std::floor(tyMinD));
    const int ty1 = static_cast<int>(std::floor(tyMaxD));
    const int maxIdx = (1 << zoom_) - 1;

    struct Cell {
        int x;
        int y;
    };
    QVector<Cell> cells;
    QStringList keys;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            if (tx < 0 || ty < 0 || tx > maxIdx || ty > maxIdx) continue;
            cells.append(Cell{tx, ty});
            keys << QStringLiteral("%1_%2_%3").arg(zoom_).arg(tx).arg(ty);
        }
    }
    if (cells.isEmpty()) return;

    // 卫星模式要影像 + 标注两层，分母同步放大，避免「刚加载一半就判定完成」
    const int factor = satellite_ ? 2 : 1;
    if (keys != requiredKeys_) {
        requiredKeys_ = keys;
        counted_.clear();
        tileTotal_ = cells.size() * factor;
        tileOk_ = 0;
        tileFailed_ = 0;
        tilesFellBack_ = false;
        tilesUsable_ = false;
    }

    for (const Cell& c : cells) {
        const int serverIdx = ((c.x + c.y) & 3) + 1;
        if (satellite_) {
            requestTile(QStringLiteral("amapsat"),
                        amapSatelliteTileUrl(c.x, c.y, zoom_, serverIdx), zoom_, c.x, c.y);
            requestTile(QStringLiteral("amaplbl"),
                        amapLabelTileUrl(c.x, c.y, zoom_, serverIdx), zoom_, c.x, c.y);
        } else {
            requestTile(QStringLiteral("amap2d"),
                        amapVectorTileUrl(c.x, c.y, zoom_, serverIdx), zoom_, c.x, c.y);
        }
    }
}

void NearbyMapWidget::requestTile(const QString& layer, const QString& url, int z, int x, int y) {
    const QString key = QStringLiteral("%1_%2_%3_%4").arg(layer).arg(z).arg(x).arg(y);
    if (tiles_.contains(key) && !tiles_.value(key).isNull()) {
        if (!counted_.contains(key)) {
            counted_.insert(key);
            ++tileOk_;
            evaluateTileState();
        }
        return;
    }
    if (inflight_.contains(key)) return;

    const QString cacheFile = tileCachePath(layer, z, x, y);
    if (QFile::exists(cacheFile)) {
        QPixmap cached(cacheFile);
        if (!cached.isNull()) {
            tiles_.insert(key, cached);
            if (!counted_.contains(key)) {
                counted_.insert(key);
                ++tileOk_;
                evaluateTileState();
            }
            return;
        }
    }

    // 优先走自建服务器瓦片代理缓存，失败时自动回退直连高德
    const QString proxyUrl = serverTileUrl(layer, x, y, z);
    const QString primaryUrl = proxyUrl.isEmpty() ? url : proxyUrl;
    const QString fallbackUrl = proxyUrl.isEmpty() ? QString() : url;

    inflight_.insert(key);
    QNetworkRequest req{QUrl(primaryUrl)};
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, key, cacheFile, fallbackUrl]() {
        reply->deleteLater();
        QPixmap pm;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            if (pm.loadFromData(data)) {
                inflight_.remove(key);
                QFile out(cacheFile);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(data);
                    out.close();
                    pruneTileCacheIfNeeded();
                }
                onTileReady(key, pm);
                return;
            }
        }
        if (!fallbackUrl.isEmpty()) {
            QNetworkRequest fbReq{QUrl(fallbackUrl)};
            fbReq.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
            QNetworkReply* fbReply = net_->get(fbReq);
            connect(fbReply, &QNetworkReply::finished, this, [this, fbReply, key, cacheFile]() {
                fbReply->deleteLater();
                inflight_.remove(key);
                QPixmap fbPm;
                if (fbReply->error() == QNetworkReply::NoError) {
                    const QByteArray data = fbReply->readAll();
                    if (fbPm.loadFromData(data)) {
                        QFile out(cacheFile);
                        if (out.open(QIODevice::WriteOnly)) {
                            out.write(data);
                            out.close();
                            pruneTileCacheIfNeeded();
                        }
                        onTileReady(key, fbPm);
                        return;
                    }
                }
                if (!counted_.contains(key)) {
                    counted_.insert(key);
                    ++tileFailed_;
                }
                evaluateTileState();
                update();
            });
            return;
        }
        inflight_.remove(key);
        // 失败：本轮计数 +1，等整轮结束再决定是否回退
        if (!counted_.contains(key)) {
            counted_.insert(key);
            ++tileFailed_;
        }
        evaluateTileState();
        update();
    });
}

void NearbyMapWidget::onTileReady(const QString& key, const QPixmap& pm) {
    tiles_.insert(key, pm);
    if (!counted_.contains(key)) {
        counted_.insert(key);
        ++tileOk_;
    }
    evaluateTileState();
    update();
}

void NearbyMapWidget::evaluateTileState() {
    if (tileTotal_ <= 0) {
        tilesUsable_ = false;
        tilesFellBack_ = false;
        return;
    }
    const int done = tileOk_ + tileFailed_;
    // 过半到位就先显示，别让用户盯着灰底等最后几块
    tilesUsable_ = (tileOk_ * 4 >= tileTotal_ * 3);
    if (done >= tileTotal_ && !tilesUsable_) {
        tilesFellBack_ = true;  // 整轮基本失败 → 离线示意
    }
}

void NearbyMapWidget::drawTiles(QPainter& p) {
    if (!hasGeo_ || tiles_.isEmpty()) return;
    const double tilePx = 256.0 * mpp_ * scale_;
    if (tilePx <= 1.0) return;

    double fx = 0.0, fy = 0.0;
    latLonToFracTileXY(gcjLat_, gcjLon_, zoom_, fx, fy);

    const int tx0 = static_cast<int>(std::floor(fx + (0.0 - centerScreen_.x()) / tilePx));
    const int tx1 = static_cast<int>(std::floor(fx + (width() - centerScreen_.x()) / tilePx));
    const int ty0 = static_cast<int>(std::floor(fy + (0.0 - centerScreen_.y()) / tilePx));
    const int ty1 = static_cast<int>(std::floor(fy + (height() - centerScreen_.y()) / tilePx));
    const int maxIdx = (1 << zoom_) - 1;

    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRectF tileRect(0, 0, tilePx, tilePx);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            if (tx < 0 || ty < 0 || tx > maxIdx || ty > maxIdx) continue;
            const double dx = centerScreen_.x() + (tx - fx) * tilePx;
            const double dy = centerScreen_.y() + (ty - fy) * tilePx;
            const QRectF dst(dx, dy, tilePx, tilePx);
            // 先铺影像/矢量图，再叠标注层
            const QString baseKey = QStringLiteral("%1_%2_%3_%4")
                                        .arg(satellite_ ? QStringLiteral("amapsat")
                                                        : QStringLiteral("amap2d"))
                                        .arg(zoom_)
                                        .arg(tx)
                                        .arg(ty);
            const QPixmap base = tiles_.value(baseKey);
            if (!base.isNull()) p.drawPixmap(dst, base, QRectF(base.rect()));
            if (satellite_) {
                const QString lblKey = QStringLiteral("amaplbl_%1_%2_%3").arg(zoom_).arg(tx).arg(ty);
                const QPixmap lbl = tiles_.value(lblKey);
                if (!lbl.isNull()) {
                    // 高德标注层字号是按整屏地图设计的，缩到小图里会盖住我们的点位：
                    // 半透明压一层，既留地名做方位参照，又不抢设施标签的注意力
                    p.setOpacity(0.4);
                    p.drawPixmap(dst, lbl, QRectF(lbl.rect()));
                    p.setOpacity(1.0);
                }
            }
        }
    }
    if (satellite_) {
        // 小图上卫星影像偏暗，轻叠一层白纱提亮暗部（不上头，避免失真）
        p.fillRect(rect(), QColor(255, 255, 255, 14));
    }
    Q_UNUSED(tileRect);
}

void NearbyMapWidget::drawOfflineBase(QPainter& p, const QRectF& box) {
    // 离线示意：浅底色 + 等距网格 + 真实路网骨架
    p.fillRect(box, QColor(satellite_ ? "#eef2f5" : "#f8fafc"));

    const double half = halfExtent_;
    const double gridStep = half / 4.0;
    p.setPen(QPen(QColor("#eef2f7"), 1.0));
    for (int k = -4; k <= 4; ++k) {
        const double wx = centerX_ + k * gridStep;
        p.drawLine(toScreen(wx, centerY_ - half), toScreen(wx, centerY_ + half));
        const double wy = centerY_ + k * gridStep;
        p.drawLine(toScreen(centerX_ - half, wy), toScreen(centerX_ + half, wy));
    }

    if (graph_ == nullptr || center_ < 0 || center_ >= graph_->nodeCount()) return;
    const ts::DirectedGraph& g = *graph_;
    p.setPen(QPen(QColor("#cbd5e1"), 1.15, Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < g.nodeCount(); ++i) {
        const ts::DirectedGraph::NodeInfo& u = g.node(i);
        if (std::abs(u.x - centerX_) > half * 1.35 || std::abs(u.y - centerY_) > half * 1.35) continue;
        for (int a = g.firstArc(i); a != -1; a = g.nextArc(a)) {
            const int v = g.arcTarget(a);
            if (v <= i) continue;
            const ts::DirectedGraph::NodeInfo& t = g.node(v);
            if (std::abs(t.x - centerX_) > half * 1.35 || std::abs(t.y - centerY_) > half * 1.35) continue;
            p.drawLine(toScreen(u.x, u.y), toScreen(t.x, t.y));
        }
    }
}

void NearbyMapWidget::drawNorthArrow(QPainter& p, const QRectF& box) {
    // 实景底图上用白色圆底承托，避免灰箭头淹没在影像里
    const QPointF c(box.right() - 22, box.top() + 52);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 205));
    p.drawEllipse(c, 11.5, 11.5);

    p.setPen(QPen(QColor("#475569"), 1.4));
    p.drawLine(QPointF(c.x(), c.y() + 6), QPointF(c.x(), c.y() - 2));
    QPainterPath arrow;
    arrow.moveTo(c.x(), c.y() - 8);
    arrow.lineTo(c.x() - 3.4, c.y() - 1.5);
    arrow.lineTo(c.x() + 3.4, c.y() - 1.5);
    arrow.closeSubpath();
    p.fillPath(arrow, QColor("#475569"));

    QFont f = font();
    f.setPointSizeF(7.6);
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor("#475569"));
    p.drawText(QRectF(c.x() - 7, c.y() + 6, 14, 12), Qt::AlignCenter, QStringLiteral("N"));
}

// ---------------------------------------------------------------- 绘制

void NearbyMapWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(QColor("#e2e8f0"), 1.0));
    p.setBrush(QColor("#f1f5f9"));
    p.drawRoundedRect(box, 10, 10);
    p.setClipRect(box.adjusted(1, 1, -1, -1));

    if (graph_ == nullptr || center_ < 0 || center_ >= graph_->nodeCount()) {
        p.setPen(QColor("#94a3b8"));
        QFont f = font();
        f.setPointSizeF(10.5);
        p.setFont(f);
        p.drawText(box, Qt::AlignCenter, QStringLiteral("查询后在此显示周边设施分布"));
        return;
    }

    updateTransform();

    // 1) 底图：高德实景/平面瓦片优先，无网或加载失败回退离线示意
    if (hasGeo_) ensureTiles();
    if (hasGeo_ && tilesUsable_) {
        drawOfflineBase(p, box);  // 垫底：个别瓦片没到位时露出的是路网，而不是灰块
        drawTiles(p);
    } else {
        drawOfflineBase(p, box);
        if (hasGeo_ && !tilesFellBack_ && tileOk_ == 0) {
            QFont f = font();
            f.setPointSizeF(8.5);
            p.setFont(f);
            const QString tip = QStringLiteral("正在加载实景底图…");
            const QFontMetricsF fm(f);
            const double tw = fm.horizontalAdvance(tip) + 12;
            const QRectF tr(box.left() + 8, box.top() + 8, tw, fm.height() + 4);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 225));
            p.drawRoundedRect(tr, 5, 5);
            p.setPen(QColor("#475569"));
            p.drawText(tr, Qt::AlignCenter, tip);
        }
        if (hasGeo_ && tilesFellBack_) {
            QFont f = font();
            f.setPointSizeF(8.5);
            p.setFont(f);
            const QString tip = QStringLiteral("实景底图不可用 · 已切换离线示意");
            const QFontMetricsF fm(f);
            const double tw = fm.horizontalAdvance(tip) + 12;
            const QRectF tr(box.left() + 8, box.top() + 8, tw, fm.height() + 4);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(254, 243, 199, 230));
            p.drawRoundedRect(tr, 5, 5);
            p.setPen(QColor("#92400e"));
            p.drawText(tr, Qt::AlignCenter, tip);
        }
    }

    // 2) 半径圈（视图按设施分布放大时圈可能出框，用角标说明）
    const double rPx = radius_ * scale_;
    const bool circleFits = rPx <= qMin(width(), height()) * 0.46;
    p.setPen(QPen(QColor(37, 99, 235, 160), 1.6, Qt::DashLine));
    p.setBrush(QColor(37, 99, 235, 16));
    p.drawEllipse(centerScreen_, rPx, rPx);


    // 3) 点位坐标 + 重合点螺旋错开
    pointScreen_.clear();
    const ts::DirectedGraph& g = *graph_;
    for (int i = 0; i < points_.size(); ++i) {
        const ts::DirectedGraph::NodeInfo& n = g.node(points_[i].nodeId);
        QPointF sp = toScreen(n.x, n.y);
        // 多个设施往往挂在同一个路口、或彼此只差十几米：沿小螺旋错开，
        // 否则圆点会叠成一坨、编号只剩一个
        int dup = 0;
        for (int j = 0; j < pointScreen_.size(); ++j) {
            const QPointF d = pointScreen_[j] - sp;
            if (d.x() * d.x() + d.y() * d.y() < 400.0) ++dup;  // 20px 内视为太近
        }
        if (dup > 0) {
            const double ang = 0.7 + dup * 2.1;
            sp += QPointF(std::cos(ang), std::sin(ang)) * (17.0 + 4.0 * dup);
        }
        pointScreen_.append(sp);
    }
    if (!pointScreen_.isEmpty()) {
        p.setPen(QPen(QColor(255, 255, 255, 210), 3.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(centerScreen_, pointScreen_[0]);
        p.setPen(QPen(QColor(37, 99, 235, 220), 1.5, Qt::DashLine));
        p.drawLine(centerScreen_, pointScreen_[0]);
    }

    // 4) 设施点位 + 避让标签（实景底图上标签加半透明白底，保证可读）
    QVector<QRectF> used;
    QFont labelFont = font();
    labelFont.setPointSizeF(9.0);
    QFont rankFont = font();
    rankFont.setPointSizeF(7.8);
    rankFont.setBold(true);

    auto drawLabel = [&](const QRectF& tr, const QString& text, const QColor& color) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 216));
        p.drawRoundedRect(tr.adjusted(-1, 0, 1, 0), 4, 4);
        p.setPen(color);
        p.setFont(labelFont);
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, text);
    };

    // 圆心标签先占位，避免被设施标签压住
    {
        const QString text = centerName_.isEmpty() ? QStringLiteral("查询中心")
                                                   : QStringLiteral("中心 · %1").arg(centerName_);
        const QFontMetricsF fm(labelFont);
        const double tw = fm.horizontalAdvance(text) + 8;
        QRectF tr(centerScreen_.x() - tw / 2.0, centerScreen_.y() + 12.0, tw, fm.height());
        if (tr.right() > box.right() - 4) tr.moveRight(box.right() - 4);
        if (tr.left() < box.left() + 4) tr.moveLeft(box.left() + 4);
        drawLabel(tr, text, QColor("#065f46"));
        used.append(tr);
    }
    for (int i = 0; i < points_.size(); ++i) {
        const QPointF sp = pointScreen_[i];
        if (!box.contains(sp)) continue;
        if (points_[i].nodeId == center_) continue;  // 与圆心重合（距离 0 的起点）不重复标注
        const bool active = (i == highlight_ || i == hover_);
        const double r = active ? 10.5 : 8.0;

        if (active) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(37, 99, 235, 55));
            p.drawEllipse(sp, r + 5, r + 5);
        }
        p.setPen(QPen(Qt::white, 2.0));
        p.setBrush(colorFor(points_[i].category));
        p.drawEllipse(sp, r, r);

        p.setFont(rankFont);
        p.setPen(Qt::white);
        p.drawText(QRectF(sp.x() - 8, sp.y() - 8, 16, 16), Qt::AlignCenter,
                   QString::number(i + 1));
        used.append(QRectF(sp.x() - r - 1.5, sp.y() - r - 1.5, 2 * r + 3, 2 * r + 3));

        const QFontMetricsF fm(labelFont);
        const QString text = QStringLiteral("%1 · %2")
                                 .arg(points_[i].name, formatMeters(points_[i].roadDistance));
        const double tw = fm.horizontalAdvance(text) + 8;
        double lx = sp.x() + r + 4;
        if (lx + tw > box.right() - 4) lx = sp.x() - r - 4 - tw;
        QRectF tr(lx, sp.y() - fm.height() / 2.0, tw, fm.height());
        bool collide = false;
        for (const QRectF& u : used) {
            if (u.intersects(tr.adjusted(-2, -1, 2, 1))) {
                collide = true;
                break;
            }
        }
        if (collide || lx < box.left() + 2) continue;
        used.append(tr);
        drawLabel(tr, text, QColor(active ? "#1d4ed8" : "#1e293b"));
    }

    // 5) 圆心标记（绿点 + 白边）
    p.setPen(QPen(Qt::white, 2.5));
    p.setBrush(QColor("#10b981"));
    p.drawEllipse(centerScreen_, 8.5, 8.5);

    // 6) 比例尺
    const double barMeters = niceBarMeters(halfExtent_ / 2.0);
    const double barPx = barMeters * scale_;
    const double bx = box.left() + 12;
    const double by = box.bottom() - 14;
    // 实景底图上比例尺加白底，避免和影像混在一起
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 190));
    p.drawRoundedRect(QRectF(bx - 6, by - 25, barPx + 12, 32), 4, 4);
    p.setPen(QPen(QColor("#475569"), 2.0));
    p.drawLine(QPointF(bx, by), QPointF(bx + barPx, by));
    p.drawLine(QPointF(bx, by - 3), QPointF(bx, by + 3));
    p.drawLine(QPointF(bx + barPx, by - 3), QPointF(bx + barPx, by + 3));

    QFont tiny = font();
    tiny.setPointSizeF(8.5);
    p.setFont(tiny);
    p.setPen(QColor("#475569"));
    p.drawText(QPointF(bx, by - 6), formatMeters(barMeters));

    const QString radiusText = circleFits
                                   ? QStringLiteral("半径 %1").arg(formatMeters(radius_))
                                   : QStringLiteral("半径 %1（圈在视野外）").arg(formatMeters(radius_));
    const QFontMetricsF fmTiny(tiny);
    const double rw = fmTiny.horizontalAdvance(radiusText);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 190));
    p.drawRoundedRect(QRectF(box.right() - rw - 18, by - 25, rw + 12, 32), 4, 4);
    p.setPen(QColor("#475569"));
    p.drawText(QPointF(box.right() - rw - 12, by - 6), radiusText);

    // 7) 指北针（避开右上角的实景/平面切换按钮）
    drawNorthArrow(p, box);

    // 8) 底图来源角标（尊重数据版权，也告诉用户这是实景图）
    if (hasGeo_ && tilesUsable_) {
        QFont f = font();
        f.setPointSizeF(7.6);
        p.setFont(f);
        const QString credit = satellite_ ? QStringLiteral("高德卫星影像 · GCJ-02")
                                          : QStringLiteral("高德地图 · GCJ-02");
        const QFontMetricsF fmc(f);
        const double cw = fmc.horizontalAdvance(credit) + 12;
        const QRectF cr(box.left() + 8, box.top() + 8, cw, fmc.height() + 4);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(15, 23, 42, 155));
        p.drawRoundedRect(cr, 4, 4);
        p.setPen(QColor(255, 255, 255, 235));
        p.drawText(cr, Qt::AlignCenter, credit);
    }
}

void NearbyMapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const int idx = hitTest(event->pos());
        if (idx >= 0) {
            emit pointActivated(idx);
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void NearbyMapWidget::mouseMoveEvent(QMouseEvent* event) {
    const int idx = hitTest(event->pos());
    if (idx != hover_) {
        hover_ = idx;
        setCursor(idx >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void NearbyMapWidget::leaveEvent(QEvent* event) {
    if (hover_ != -1) {
        hover_ = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

}  // namespace travel::ui
