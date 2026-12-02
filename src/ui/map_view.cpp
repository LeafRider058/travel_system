// src/ui/map_view.cpp
#include "map_view.h"

#include <QBrush>
#include <QGraphicsEllipseItem>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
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
}  // namespace

MapView::MapView(QWidget* parent) : QGraphicsView(parent) {
    scene_ = new QGraphicsScene(this);
    setScene(scene_);
    setRenderHint(QPainter::Antialiasing, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setBackgroundBrush(QColor(248, 249, 251));
    setMinimumSize(680, 560);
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
    drawRoads();
    drawNodes();
    drawSelection();
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-40, -40, 40, 40));
    needsFit_ = true;
    fitAll();
}

QColor MapView::roadColor(double congestion) const {
    // 拥挤度越低越绿，越高越红（c=1 畅通，c 越小越拥堵）
    const double load = 1.0 - congestion;  // 0 = 畅通, 1 = 最堵
    const int r = static_cast<int>(60 + 195 * load);
    const int gg = static_cast<int>(170 - 110 * load);
    const int b = static_cast<int>(110 - 60 * load);
    return QColor(std::min(255, r), std::max(40, gg), std::max(40, b));
}

void MapView::drawRoads() {
    const ts::DirectedGraph& g = service_->graph();
    for (int e = 0; e < g.edgeCount(); ++e) {
        const auto& edge = g.edge(e);
        const auto& a = g.node(edge.u);
        const auto& b = g.node(edge.v);
        QPen pen(roadColor(g.congestion(e, clock_)));
        const bool main = (edge.mask & ts::kModeShuttle) != 0;
        pen.setWidthF(main ? 4.2 : 2.2);
        pen.setCapStyle(Qt::RoundCap);
        auto* item = scene_->addLine(QLineF(mapPoint(a.x, a.y), mapPoint(b.x, b.y)), pen);
        item->setZValue(0);
        roadItems_.append(item);  // 保持与 edgeId 同序
    }
}

void MapView::drawNodes() {
    const ts::DirectedGraph& g = service_->graph();
    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        const QPointF p = mapPoint(n.x, n.y);
        QColor fill(150, 160, 175);
        double radius = 3.0;
        switch (n.kind) {
            case ts::NodeKind::Attraction: fill = QColor(238, 132, 60); radius = 6.5; break;
            case ts::NodeKind::Teaching: fill = QColor(70, 130, 220); radius = 6.5; break;
            case ts::NodeKind::Dormitory: fill = QColor(140, 110, 200); radius = 5.5; break;
            case ts::NodeKind::Office: fill = QColor(90, 160, 170); radius = 5.5; break;
            case ts::NodeKind::Library: fill = QColor(60, 110, 180); radius = 6.5; break;
            case ts::NodeKind::Facility: fill = QColor(235, 190, 70); radius = 4.5; break;
            default: fill = QColor(165, 172, 185); radius = 3.0; break;
        }
        auto* dot = scene_->addEllipse(p.x() - radius, p.y() - radius, radius * 2, radius * 2,
                                       QPen(QColor(255, 255, 255), 1.0), QBrush(fill));
        dot->setZValue(2);
        dot->setData(kNodeRole, i);
        dot->setToolTip(QString::fromStdString(n.name));

        const bool wantLabel =
            (n.kind != ts::NodeKind::Intersection) &&
            (n.kind != ts::NodeKind::Facility || showFacilityLabels_);
        if (wantLabel) {
            auto* label = scene_->addSimpleText(QString::fromStdString(n.name),
                                                QFont(QStringLiteral("Microsoft YaHei"), 7));
            label->setBrush(QColor(70, 76, 88));
            label->setPos(p.x() + radius + 2, p.y() - radius - 2);
            label->setZValue(3);
            label->setData(kNodeRole, i);
        }
    }
}

void MapView::drawSelection() {
    for (QGraphicsItem* item : selectionItems_) scene_->removeItem(item);
    selectionItems_.clear();
    if (service_ == nullptr) return;
    const ts::DirectedGraph& g = service_->graph();

    if (start_ >= 0 && start_ < g.nodeCount()) {
        const auto& n = g.node(start_);
        const QPointF p = mapPoint(n.x, n.y);
        auto* ring = scene_->addEllipse(p.x() - 11, p.y() - 11, 22, 22,
                                        QPen(QColor(34, 139, 34), 2.4), QBrush(Qt::NoBrush));
        ring->setZValue(6);
        selectionItems_.append(ring);
        auto* text = scene_->addSimpleText(QStringLiteral("起"));
        text->setBrush(QColor(34, 139, 34));
        text->setPos(p.x() - 6, p.y() - 24);
        text->setZValue(6);
        selectionItems_.append(text);
    }
    for (int i = 0; i < targets_.size(); ++i) {
        const ts::NodeId id = targets_[i];
        if (id < 0 || id >= g.nodeCount()) continue;
        const auto& n = g.node(id);
        const QPointF p = mapPoint(n.x, n.y);
        auto* ring = scene_->addEllipse(p.x() - 10, p.y() - 10, 20, 20,
                                        QPen(QColor(200, 40, 40), 2.2), QBrush(Qt::NoBrush));
        ring->setZValue(6);
        selectionItems_.append(ring);
        auto* text = scene_->addSimpleText(QString::number(i + 1));
        text->setBrush(QColor(200, 40, 40));
        text->setPos(p.x() - 3, p.y() - 23);
        text->setZValue(6);
        selectionItems_.append(text);
    }
}

void MapView::clearOverlay() {
    for (QGraphicsItem* item : pathItems_) {
        scene_->removeItem(item);
        delete item;
    }
    pathItems_.clear();
}

void MapView::showSinglePath(const ts::ArrayList<ts::NodeId>& path) {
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
    auto* item = scene_->addPath(pp, QPen(QColor(20, 120, 220, 220), 5.0, Qt::SolidLine,
                                         Qt::RoundCap, Qt::RoundJoin));
    item->setZValue(5);
    pathItems_.append(item);
}

void MapView::showRoundTripPath(const ts::ArrayList<ts::NodeId>& path) {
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
    auto* item = scene_->addPath(pp, QPen(QColor(210, 90, 20, 230), 5.0, Qt::SolidLine,
                                         Qt::RoundCap, Qt::RoundJoin));
    item->setZValue(5);
    pathItems_.append(item);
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
                // 不 return，保持拖拽平移可用（Shift 拖动时才平移）
                if (!(event->modifiers() & Qt::ShiftModifier)) {
                    event->accept();
                    return;
                }
            }
        }
    }
    QGraphicsView::mousePressEvent(event);
}
