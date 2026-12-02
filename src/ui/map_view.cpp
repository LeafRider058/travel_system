// src/ui/map_view.cpp
// 高德/商业地图风格矢量地图视图：地形绿地水系底图、双层描边实时路况道路、
// 发光导航路径与方向箭头、圆角白底 POI 标签、水滴起终点标记
#include "map_view.h"

#include <QBrush>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsEllipseItem>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QShowEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kNodeRole = 0;

QPointF mapPoint(double x, double y) { return QPointF(x, -y); }

// 构造地图水滴 Pin 路径（尖端在 (0, 0)，圆头在上方）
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

}  // namespace

MapView::MapView(QWidget* parent) : QGraphicsView(parent) {
    scene_ = new QGraphicsScene(this);
    setScene(scene_);
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setRenderHint(QPainter::SmoothPixmapTransform, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    setBackgroundBrush(QColor(242, 245, 240));  // 商业地图暖灰绿底色
    setMinimumSize(620, 520);
}

void MapView::setService(const ts::RouteService* service) {
    service_ = service;
    rebuild();
}

void MapView::rebuild() {
    scene_->clear();
    selectionItems_.clear();
    pathItems_.clear();
    roadItems_.clear();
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

    drawBackdrop();
    drawRoads();
    drawNodes();
    drawSelection();
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-48, -48, 48, 48));
    needsFit_ = true;
    fitAll();
}

void MapView::drawBackdrop() {
    const double w = std::max(100.0, maxX_ - minX_);
    const double h = std::max(100.0, maxY_ - minY_);
    const QRectF bounds(minX_ - w * 0.08, -maxY_ - h * 0.08, w * 1.16, h * 1.16);

    // 园区整体浅色地块轮廓
    QPainterPath basePatch;
    basePatch.addRoundedRect(bounds, 22, 22);
    auto* baseItem = scene_->addPath(basePatch, QPen(QColor(214, 224, 214), 1.5),
                                     QBrush(QColor(246, 248, 244)));
    baseItem->setZValue(-10);

    // 装饰性公园绿地色块（提升真实景区/校园地图质感）
    auto addGreenPatch = [&](double rx, double ry, double rw, double rh, double rad) {
        QPainterPath p;
        p.addRoundedRect(bounds.left() + bounds.width() * rx,
                         bounds.top() + bounds.height() * ry,
                         bounds.width() * rw,
                         bounds.height() * rh, rad, rad);
        auto* item = scene_->addPath(p, QPen(QColor(198, 228, 198), 1.0),
                                     QBrush(QColor(221, 240, 220, 210)));
        item->setZValue(-9);
    };
    addGreenPatch(0.03, 0.05, 0.34, 0.28, 24);
    addGreenPatch(0.62, 0.06, 0.33, 0.24, 24);
    addGreenPatch(0.05, 0.66, 0.28, 0.28, 24);
    addGreenPatch(0.58, 0.68, 0.36, 0.26, 24);

    // 装饰性湖泊/水系（景区更大、校园更精致）
    const bool isScenic = (service_->site().kind == ts::SiteKind::Scenic);
    QPainterPath water;
    const double wx = bounds.left() + bounds.width() * (isScenic ? 0.56 : 0.66);
    const double wy = bounds.top() + bounds.height() * (isScenic ? 0.34 : 0.38);
    const double ww = bounds.width() * (isScenic ? 0.28 : 0.18);
    const double wh = bounds.height() * (isScenic ? 0.22 : 0.14);
    water.addRoundedRect(wx, wy, ww, wh, wh * 0.45, wh * 0.45);
    auto* waterItem = scene_->addPath(water, QPen(QColor(168, 214, 245), 1.6),
                                      QBrush(QColor(204, 232, 250, 220)));
    waterItem->setZValue(-8);
}

QColor MapView::roadColor(double congestion) const {
    // 商业导航鲜明路况三色：畅通绿 / 缓行橙黄 / 拥堵红
    if (congestion >= 0.72) {
        return QColor(34, 197, 94);   // 翡翠畅通绿
    }
    if (congestion >= 0.45) {
        return QColor(245, 158, 11);  // 琥珀缓行橙
    }
    return QColor(239, 68, 68);       // 珊瑚拥堵红
}

void MapView::drawRoads() {
    const ts::DirectedGraph& g = service_->graph();
    for (int e = 0; e < g.edgeCount(); ++e) {
        const auto& edge = g.edge(e);
        const auto& a = g.node(edge.u);
        const auto& b = g.node(edge.v);
        const QLineF seg(mapPoint(a.x, a.y), mapPoint(b.x, b.y));
        const bool mainRoad = (edge.mask & ts::kModeShuttle) != 0;

        // 外层道路描边（高德风格双层路网）
        QPen casingPen(mainRoad ? QColor(255, 255, 255) : QColor(226, 232, 240));
        casingPen.setWidthF(mainRoad ? 8.2 : 5.0);
        casingPen.setCapStyle(Qt::RoundCap);
        auto* casing = scene_->addLine(seg, casingPen);
        casing->setZValue(-2);

        // 内层实时路况着色
        QPen fillPen(roadColor(g.congestion(e, clock_)));
        fillPen.setWidthF(mainRoad ? 4.8 : 2.6);
        fillPen.setCapStyle(Qt::RoundCap);
        auto* item = scene_->addLine(seg, fillPen);
        item->setZValue(0);
        roadItems_.append(item);  // 保持与 edgeId 同序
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
            default: fill = QColor(180, 188, 200); radius = 2.4; break;
        }

        // 建筑物微弱建筑底垫
        if (n.kind != ts::NodeKind::Intersection && n.kind != ts::NodeKind::Facility) {
            auto* pad = scene_->addEllipse(p.x() - radius - 2.5, p.y() - radius - 2.5,
                                           (radius + 2.5) * 2, (radius + 2.5) * 2,
                                           Qt::NoPen, QBrush(QColor(fill.red(), fill.green(), fill.blue(), 42)));
            pad->setZValue(1);
        }

        auto* dot = scene_->addEllipse(p.x() - radius, p.y() - radius, radius * 2, radius * 2,
                                       QPen(QColor(255, 255, 255), 1.6), QBrush(fill));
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

            // 圆角白底胶囊标签（确保叠加在道路上也清晰可读）
            QPainterPath pill;
            pill.addRoundedRect(pos.x() - 4.0, pos.y() - 1.5, tr.width() + 8.0, tr.height() + 3.0, 4.5, 4.5);
            auto* bg = scene_->addPath(pill, QPen(QColor(203, 213, 225, 180), 0.7),
                                       QBrush(QColor(255, 255, 255, 228)));
            bg->setZValue(3);
            bg->setData(kNodeRole, i);

            auto* label = scene_->addSimpleText(text, labelFont);
            label->setBrush(QColor(30, 41, 59));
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
        // 底部柔和阴影椭圆
        auto* shadow = scene_->addEllipse(p.x() - 7, p.y() - 3, 14, 6, Qt::NoPen,
                                          QBrush(QColor(15, 23, 42, 65)));
        shadow->setZValue(6.8);
        selectionItems_.append(shadow);

        // 水滴形 Pin
        auto* pin = scene_->addPath(makePinPath(11.0), QPen(QColor(255, 255, 255), 2.0),
                                    QBrush(color));
        pin->setPos(p);
        pin->setZValue(7.0);
        selectionItems_.append(pin);

        // 中心文字
        QFont f(QStringLiteral("Microsoft YaHei UI"), 8, QFont::Bold);
        auto* txt = scene_->addSimpleText(badgeText, f);
        txt->setBrush(QColor(255, 255, 255));
        const QRectF br = txt->boundingRect();
        txt->setPos(p.x() - br.width() * 0.5, p.y() - 16.0 - br.height() * 0.5);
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

    // 第 1 层：外发光光晕
    auto* halo = scene_->addPath(pp, QPen(haloColor, 13.0, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    halo->setZValue(4.5);
    pathItems_.append(halo);

    // 第 2 层：白色描边
    auto* border = scene_->addPath(pp, QPen(QColor(255, 255, 255, 235), 8.2, Qt::SolidLine,
                                            Qt::RoundCap, Qt::RoundJoin));
    border->setZValue(4.8);
    pathItems_.append(border);

    // 第 3 层：高饱和导航主路径
    auto* core = scene_->addPath(pp, QPen(coreColor, 5.4, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    core->setZValue(5.0);
    pathItems_.append(core);

    // 沿路径每隔一段绘制白色方向箭头（高德导航风格）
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

        auto* arrow = scene_->addPath(chevron, QPen(QColor(255, 255, 255, 235), 1.7,
                                                    Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        arrow->setZValue(5.5);
        pathItems_.append(arrow);
    }
}

void MapView::showSinglePath(const ts::ArrayList<ts::NodeId>& path) {
    drawRouteRibbon(path, QColor(22, 119, 255), QColor(22, 119, 255, 72));
}

void MapView::showRoundTripPath(const ts::ArrayList<ts::NodeId>& path) {
    drawRouteRibbon(path, QColor(124, 58, 237), QColor(124, 58, 237, 72));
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
