// src/ui/map_renderer.cpp
// 矢量瓦片渲染实现。
#include "map_renderer.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPen>
#include <QPolygonF>

#include <algorithm>
#include <cmath>

namespace travel::ui {
namespace {

QColor roadDefaultColor(const TileFeature& f) {
    const int cls = f.props.value(QStringLiteral("cls"), 0).toInt();
    return cls == 1 ? QColor(255, 255, 255) : QColor(255, 255, 255);
}

QColor mix(const QColor& a, const QColor& b, double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    return QColor(static_cast<int>(a.red() * (1 - u) + b.red() * u),
                  static_cast<int>(a.green() * (1 - u) + b.green() * u),
                  static_cast<int>(a.blue() * (1 - u) + b.blue() * u),
                  static_cast<int>(a.alpha() * (1 - u) + b.alpha() * u));
}

}  // namespace

double MapRenderer::px(double screenPx) const {
    // 样式值以屏幕像素给出；绘制发生在场景坐标系里（painter 带着
    // 「场景 -> 设备」变换），所以要除以本帧的缩放比例换算回场景单位。
    return screenPx / viewScale_;
}

MapRenderer::MapRenderer() = default;

void MapRenderer::beginFrame() {
    occupied_.clear();
    laidOutLabels_ = 0;
}

QPainterPath MapRenderer::buildPath(const TileFeature& f, const QTransform& t) const {
    QPainterPath p;
    if (f.points.isEmpty()) return p;
    p.moveTo(t.map(f.points[0]));
    for (int i = 1; i < f.points.size(); ++i) {
        p.lineTo(t.map(f.points[i]));
    }
    if (f.geom == TileGeomType::Polygon) p.closeSubpath();
    return p;
}

void MapRenderer::drawLayer(QPainter* painter,
                            TileLayerId layer,
                            const VectorTile& tile,
                            const QTransform& tileToScreen) const {
    if (painter == nullptr) return;
    switch (layer) {
        case TileLayerId::Roads: drawRoads(painter, tile, tileToScreen); break;
        case TileLayerId::Buildings: drawBuildings(painter, tile, tileToScreen); break;
        case TileLayerId::Labels: drawLabels(painter, tile, tileToScreen); break;
        default: break;  // Water / Boundary：本项目暂无该层数据，留空
    }
}

void MapRenderer::drawRoads(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    painter->save();
    painter->setBrush(Qt::NoBrush);

    // 两遍绘制：先所有描边（在底层），再所有路面（在上层），避免同层相互盖断
    if (style_.drawCasing) {
        for (const TileFeature& f : tile.features) {
            if (f.layer != TileLayerId::Roads) continue;
            const int cls = f.props.value(QStringLiteral("cls"), 0).toInt();
            QPen pen(cls == 1 ? style_.mainCasing : style_.minorCasing);
            pen.setWidthF(px(cls == 1 ? style_.mainCasingPx : style_.minorCasingPx));
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            painter->setPen(pen);
            painter->drawPath(buildPath(f, t));
        }
    }

    for (const TileFeature& f : tile.features) {
        if (f.layer != TileLayerId::Roads) continue;
        const int cls = f.props.value(QStringLiteral("cls"), 0).toInt();
        QColor color = (roadColorFn_ != nullptr) ? roadColorFn_(f) : roadDefaultColor(f);
        if (cls != 1) {
            // 次要道路：把彩色压淡一点，避免主次抢视觉
            QColor faded = mix(color, QColor(255, 255, 255), 0.35);
            faded.setAlpha(color.alpha());
            color = faded;
        }
        QPen pen(color);
        pen.setWidthF(px(cls == 1 ? style_.mainCorePx : style_.minorCorePx));
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter->setPen(pen);
        painter->drawPath(buildPath(f, t));
    }
    painter->restore();
    painter->restore();
}

bool MapRenderer::tryPlaceLabel(const QRectF& rect) const {
    for (const QRectF& used : occupied_) {
        if (used.intersects(rect)) return false;
    }
    occupied_.append(rect);
    return true;
}

void MapRenderer::drawBuildings(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    painter->save();
    painter->setPen(QPen(style_.buildingStroke, px(style_.buildingStrokePx)));
    painter->setBrush(style_.buildingFill);
    for (const TileFeature& f : tile.features) {
        if (f.layer != TileLayerId::Buildings) continue;
        if (f.points.size() < 3) continue;
        painter->drawPath(buildPath(f, t));
    }
    painter->restore();
}

void MapRenderer::drawLabels(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    // 收集本瓦片注记并按 rank 升序（rank 小 = 更重要）
    struct Item {
        QPointF screen;
        QString text;
        int rank;
        bool facility;
    };
    QVector<Item> items;
    items.reserve(tile.features.size());
    for (const TileFeature& f : tile.features) {
        if (f.layer != TileLayerId::Labels || f.points.isEmpty()) continue;
        Item it;
        it.screen = t.map(f.points[0]);
        it.text = f.props.value(QStringLiteral("name")).toString();
        it.rank = f.props.value(QStringLiteral("rank"), 5).toInt();
        it.facility = it.rank >= 5;
        if (it.facility && !showFacilityLabels_) continue;
        if (it.text.isEmpty()) continue;
        items.append(it);
    }
    std::sort(items.begin(), items.end(),
              [](const Item& a, const Item& b) { return a.rank < b.rank; });

    painter->save();
    for (const Item& it : items) {
        const double fontPx = it.facility ? style_.facilityLabelPx : style_.labelPx;
        QFont font(QStringLiteral("Microsoft YaHei UI"));
        font.setPixelSize(std::max(1, static_cast<int>(std::lround(px(fontPx)))));
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF fm(font);
        const QRectF textRect = fm.boundingRect(it.text);
        const double pad = px(style_.labelPaddingPx);
        const double boxW = textRect.width() + pad * 2.0;
        const double boxH = textRect.height() + pad * 1.4;
        // 标签放在点位右上，留 3px 偏移
        QRectF box(it.screen.x() + px(4.0), it.screen.y() - boxH * 0.5, boxW, boxH);
        if (!tryPlaceLabel(box)) continue;

        QPainterPath pill;
        pill.addRoundedRect(box, px(4.0), px(4.0));
        painter->setPen(QPen(style_.labelBorder, px(0.8)));
        painter->setBrush(style_.labelBg);
        painter->drawPath(pill);

        painter->setPen(Qt::NoPen);
        painter->setBrush(Qt::NoBrush);
        painter->setFont(font);
        painter->setPen(style_.labelText);
        painter->drawText(box.adjusted(pad, 0, -pad, 0), Qt::AlignVCenter | Qt::AlignLeft, it.text);
        ++laidOutLabels_;
    }
    painter->restore();
}

}  // namespace travel::ui
