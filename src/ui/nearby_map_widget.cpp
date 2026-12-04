// src/ui/nearby_map_widget.cpp
#include "nearby_map_widget.h"

#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <cmath>

namespace travel::ui {

namespace {
constexpr double kPadding = 16.0;

QString formatMeters(double m) {
    if (m >= 1000.0) return QStringLiteral("%1 km").arg(m / 1000.0, 0, 'f', 2);
    return QStringLiteral("%1 m").arg(m, 0, 'f', 0);
}

// 取一个「好看」的比例尺长度：50 / 100 / 200 / 500 / 1000 米
double niceBarMeters(double raw) {
    const double steps[] = {20, 50, 100, 200, 500, 1000, 2000};
    for (double s : steps) {
        if (raw <= s) return s;
    }
    return 2000;
}
}  // namespace

NearbyMapWidget::NearbyMapWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(210);
    setMouseTracking(true);
    setCursor(Qt::ArrowCursor);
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
    update();
}

void NearbyMapWidget::setPoints(const QVector<Point>& points) {
    points_ = points;
    pointScreen_.clear();
    highlight_ = -1;
    hover_ = -1;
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

void NearbyMapWidget::setHighlightIndex(int index) {
    if (highlight_ == index) return;
    highlight_ = (index >= 0 && index < points_.size()) ? index : -1;
    update();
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
    scale_ = qMin(availW, availH) / (2.0 * halfExtent_);
    centerScreen_ = QPointF(width() / 2.0, height() / 2.0);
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

void NearbyMapWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(QPen(QColor("#e2e8f0"), 1.0));
    p.setBrush(QColor("#f8fafc"));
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
    const double half = halfExtent_;

    // 1) 底纹网格：把视野等分，帮助判断距离
    const double gridStep = half / 4.0;
    p.setPen(QPen(QColor("#eef2f7"), 1.0));
    for (int k = -4; k <= 4; ++k) {
        const double wx = centerX_ + k * gridStep;
        const QPointF a = toScreen(wx, centerY_ - half);
        const QPointF b = toScreen(wx, centerY_ + half);
        p.drawLine(a, b);
        const double wy = centerY_ + k * gridStep;
        p.drawLine(toScreen(centerX_ - half, wy), toScreen(centerX_ + half, wy));
    }

    // 2) 真实路网骨架（只用落在视野内的边，双向边只画一次）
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

    // 3) 半径圈（视图被放大到设施分布时，圈可能落在视野外，用角标说明）
    const double rPx = radius_ * scale_;
    const bool circleFits = rPx <= qMin(width(), height()) * 0.46;
    p.setPen(QPen(QColor("#93c5fd"), 1.4, Qt::DashLine));
    p.setBrush(QColor(37, 99, 235, 14));
    p.drawEllipse(centerScreen_, rPx, rPx);
    if (!circleFits) {
        QFont tiny0 = font();
        tiny0.setPointSizeF(8.5);
        p.setFont(tiny0);
        p.setPen(QColor("#64748b"));
        p.drawText(QPointF(box.left() + 10, box.top() + 16),
                   QStringLiteral("视图已按设施分布放大 · 搜索半径 %1").arg(formatMeters(radius_)));
    }

    // 4) 到最近设施的直线参考（虚线）
    pointScreen_.clear();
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
        p.setPen(QPen(QColor("#94a3b8"), 1.2, Qt::DashLine));
        p.drawLine(centerScreen_, pointScreen_[0]);
    }

    // 5) 设施点位 + 避让标签
    QVector<QRectF> used;
    QFont labelFont = font();
    labelFont.setPointSizeF(9.0);
    QFont rankFont = font();
    rankFont.setPointSizeF(7.8);
    rankFont.setBold(true);

    // 圆心标签先占位，避免被设施标签压住
    {
        p.setFont(labelFont);
        const QString text = centerName_.isEmpty() ? QStringLiteral("查询中心")
                                                   : QStringLiteral("中心 · %1").arg(centerName_);
        const QFontMetricsF fm(labelFont);
        const double tw = fm.horizontalAdvance(text) + 8;
        QRectF tr(centerScreen_.x() - tw / 2.0, centerScreen_.y() + 12.0, tw, fm.height());
        if (tr.right() > box.right() - 4) tr.moveRight(box.right() - 4);
        if (tr.left() < box.left() + 4) tr.moveLeft(box.left() + 4);
        p.setPen(QColor("#065f46"));
        p.drawText(tr, Qt::AlignCenter, text);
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
            p.setBrush(QColor(37, 99, 235, 40));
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

        p.setFont(labelFont);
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
        p.setPen(QColor(active ? "#1d4ed8" : "#334155"));
        p.drawText(tr, Qt::AlignVCenter | Qt::AlignLeft, text);
    }

    // 6) 圆心标记（绿点 + 白边）
    p.setPen(QPen(Qt::white, 2.5));
    p.setBrush(QColor("#10b981"));
    p.drawEllipse(centerScreen_, 8.5, 8.5);

    // 7) 比例尺 + 半径说明
    const double barMeters = niceBarMeters(radius_ / 4.0);
    const double barPx = barMeters * scale_;
    const double bx = box.left() + 12;
    const double by = box.bottom() - 14;
    p.setPen(QPen(QColor("#64748b"), 2.0));
    p.drawLine(QPointF(bx, by), QPointF(bx + barPx, by));
    p.drawLine(QPointF(bx, by - 3), QPointF(bx, by + 3));
    p.drawLine(QPointF(bx + barPx, by - 3), QPointF(bx + barPx, by + 3));

    QFont tiny = font();
    tiny.setPointSizeF(8.5);
    p.setFont(tiny);
    p.setPen(QColor("#64748b"));
    p.drawText(QPointF(bx, by - 6), formatMeters(barMeters));

    const QString radiusText = QStringLiteral("半径 %1").arg(formatMeters(radius_));
    const QFontMetricsF fmTiny(tiny);
    p.drawText(QPointF(box.right() - fmTiny.horizontalAdvance(radiusText) - 12, by - 6),
               radiusText);

    // 8) 指北针
    p.setPen(QPen(QColor("#94a3b8"), 1.4));
    p.drawLine(QPointF(box.right() - 18, box.top() + 24), QPointF(box.right() - 18, box.top() + 10));
    QPainterPath arrow;
    arrow.moveTo(box.right() - 18, box.top() + 8);
    arrow.lineTo(box.right() - 21, box.top() + 15);
    arrow.lineTo(box.right() - 15, box.top() + 15);
    arrow.closeSubpath();
    p.fillPath(arrow, QColor("#94a3b8"));
    p.setFont(tiny);
    p.drawText(QPointF(box.right() - 22, box.top() + 36), QStringLiteral("N"));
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
