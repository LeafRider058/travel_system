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
        case TileLayerId::Boundary: drawLanduse(painter, tile, tileToScreen); break;
        case TileLayerId::Water: drawWater(painter, tile, tileToScreen); break;
        case TileLayerId::Roads: drawRoads(painter, tile, tileToScreen); break;
        case TileLayerId::Buildings: drawBuildings(painter, tile, tileToScreen); break;
        case TileLayerId::Labels: drawLabels(painter, tile, tileToScreen); break;
        default: break;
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
            const int rcls = f.props.value(QStringLiteral("rcls"), cls == 1 ? 2 : 1).toInt();
            QPen pen(cls == 1 ? style_.mainCasing : style_.minorCasing);
            const double widthPx =
                (cls == 1 || rcls >= 2) ? style_.mainCasingPx
                                        : (rcls == 1 ? style_.minorCasingPx
                                                     : style_.minorCasingPx * 0.80);
            pen.setWidthF(px(widthPx));
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            painter->setPen(pen);
            painter->drawPath(buildPath(f, t));
        }
    }

    for (const TileFeature& f : tile.features) {
        if (f.layer != TileLayerId::Roads) continue;
        const int cls = f.props.value(QStringLiteral("cls"), 0).toInt();
        const int rcls = f.props.value(QStringLiteral("rcls"), cls == 1 ? 2 : 1).toInt();
        QColor color = (roadColorFn_ != nullptr) ? roadColorFn_(f) : roadDefaultColor(f);
        if (cls != 1 && rcls < 2) {
            // 次要道路与步行小道略柔化（向底图色过渡而非纯白），深浅主题下都保持清晰路况色相
            const double fade = (rcls == 0) ? 0.18 : 0.10;
            QColor faded = mix(color, style_.background, fade);
            faded.setAlpha(color.alpha());
            color = faded;
        }
        const double corePx =
            (cls == 1 || rcls >= 2) ? style_.mainCorePx
                                    : (rcls == 1 ? style_.minorCorePx * 1.05
                                                 : style_.minorCorePx * 0.82);
        QPen pen(color);
        pen.setWidthF(px(corePx));
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter->setPen(pen);
        painter->drawPath(buildPath(f, t));
    }
    painter->restore();
}

bool MapRenderer::tryPlaceLabel(const QRectF& rect) const {
    for (const QRectF& used : occupied_) {
        if (used.intersects(rect)) return false;
    }
    occupied_.append(rect);
    return true;
}

void MapRenderer::drawLanduse(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    painter->save();
    const double strokeW = px(0.9);
    for (const TileFeature& f : tile.features) {
        if (f.layer != TileLayerId::Boundary || f.points.size() < 3) continue;
        const QString kind = f.props.value(QStringLiteral("kind")).toString();
        QColor fill = style_.greenFill;
        QColor stroke = style_.greenStroke;
        if (kind == QStringLiteral("park")) {
            fill = style_.parkFill;
            stroke = style_.parkStroke;
        } else if (kind == QStringLiteral("plaza")) {
            fill = style_.plazaFill;
            stroke = style_.plazaStroke;
        } else if (kind == QStringLiteral("sports")) {
            fill = style_.sportsFill;
            stroke = style_.sportsStroke;
        }
        painter->setPen(QPen(stroke, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(fill);
        painter->drawPath(buildPath(f, t));
    }
    painter->restore();
}

void MapRenderer::drawWater(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    painter->save();
    const double strokeW = px(1.1);
    for (const TileFeature& f : tile.features) {
        if (f.layer != TileLayerId::Water || f.points.size() < 3) continue;
        const QPainterPath path = buildPath(f, t);
        painter->setPen(QPen(style_.waterStroke, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(style_.waterFill);
        painter->drawPath(path);

        // 在湖泊内部绘制柔和的浅色水波纹，提升高德平面图水系辨识度
        const QRectF br = path.boundingRect();
        if (br.width() > px(42.0) && br.height() > px(26.0)) {
            painter->save();
            painter->setClipPath(path, Qt::IntersectClip);
            QPen ripplePen(style_.waterRipple, px(1.1), Qt::SolidLine, Qt::RoundCap);
            painter->setPen(ripplePen);
            painter->setBrush(Qt::NoBrush);
            const double cx = br.center().x();
            const double cy = br.center().y();
            const double span = std::min(br.width() * 0.22, px(26.0));
            const double stepY = px(10.0);
            for (int r = -1; r <= 1; ++r) {
                const double y = cy + r * stepY;
                const double ox = (r == 0 ? 0.0 : (r < 0 ? -span * 0.45 : span * 0.35));
                QPainterPath wave;
                wave.moveTo(cx + ox - span * 0.5, y);
                wave.cubicTo(cx + ox - span * 0.15, y - px(2.2),
                             cx + ox + span * 0.15, y + px(2.2),
                             cx + ox + span * 0.5, y);
                painter->drawPath(wave);
            }
            painter->restore();
        }
    }
    painter->restore();
}

void MapRenderer::drawBuildings(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    painter->save();
    const double strokeW = px(style_.buildingStrokePx);
    const double shadowDx = px(2.2);
    const double shadowDy = px(2.6);

    // 先画街区辅助楼（无投影、低饱和），再画重点楼房（带高德 2.5D 风格微投影）
    for (int pass = 0; pass < 2; ++pass) {
        for (const TileFeature& f : tile.features) {
            if (f.layer != TileLayerId::Buildings) continue;
            if (f.points.size() < 3) continue;
            const int bkind = f.props.value(QStringLiteral("bkind"), 1).toInt();
            const bool isBlock = (bkind == 0);
            if ((pass == 0 && !isBlock) || (pass == 1 && isBlock)) continue;

            const QPainterPath path = buildPath(f, t);
            if (!isBlock) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(style_.buildingShadow);
                painter->drawPath(path.translated(shadowDx, shadowDy));
            }

            if (isBlock) {
                painter->setPen(QPen(style_.blockBuildingStroke, strokeW * 0.85));
                painter->setBrush(style_.blockBuildingFill);
            } else if (bkind == 2) {
                painter->setPen(QPen(style_.landmarkBuildingStroke, strokeW));
                painter->setBrush(style_.landmarkBuildingFill);
            } else {
                painter->setPen(QPen(style_.buildingStroke, strokeW));
                painter->setBrush(style_.buildingFill);
            }
            painter->drawPath(path);
        }
    }
    painter->restore();
}

void MapRenderer::drawVectorIconBadge(QPainter* painter,
                                      const QPointF& center,
                                      int iconCode,
                                      double radiusPx) const {
    if (iconCode <= 0) return;
    QColor bg(2, 132, 199);
    switch (iconCode) {
        case 1: bg = QColor(249, 115, 22); break;   // Attraction
        case 2: bg = QColor(37, 99, 235); break;    // Teaching
        case 3: bg = QColor(29, 78, 216); break;    // Library
        case 4: bg = QColor(14, 165, 233); break;   // Building
        case 10: bg = QColor(8, 145, 178); break;   // Restroom WC
        case 11: bg = QColor(234, 88, 12); break;   // Dining
        case 12: bg = QColor(146, 64, 14); break;   // Cafe
        case 13: bg = QColor(124, 58, 237); break;  // Shop
        case 14: bg = QColor(37, 99, 235); break;   // Parking P
        case 15: bg = QColor(220, 38, 38); break;   // Medical +
        case 16: bg = QColor(67, 56, 202); break;   // ReadingRoom
        case 17: bg = QColor(217, 119, 6); break;   // Courier
        case 18: bg = QColor(5, 150, 105); break;   // Transit
        case 19:
        default: bg = QColor(2, 132, 199); break;   // FacilityOther
    }

    const double u = px(1.0);
    const double r = radiusPx * u;
    painter->save();
    painter->translate(center);

    // 底部柔和阴影
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(15, 23, 42, 46));
    painter->drawEllipse(QPointF(0.0, 1.2 * u), r * 1.04, r * 1.04);

    // 统一白色外描边 + 分类彩色圆底
    painter->setPen(QPen(QColor(255, 255, 255), 1.6 * u));
    painter->setBrush(bg);
    painter->drawEllipse(QPointF(0.0, 0.0), r, r);

    // 内部纯矢量白色图形（按比例缩放，任意放大均清晰锐利）
    const double k = radiusPx / 9.2 * u;
    painter->setPen(QPen(QColor(255, 255, 255), 1.35 * k, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);

    switch (iconCode) {
        case 10: {  // WC
            QFont f(QStringLiteral("Segoe UI"));
            f.setPixelSize(std::max(1, static_cast<int>(std::lround(7.8 * k))));
            f.setWeight(QFont::Bold);
            painter->setFont(f);
            painter->drawText(QRectF(-9.0 * k, -8.0 * k, 18.0 * k, 16.0 * k), Qt::AlignCenter, QStringLiteral("WC"));
            break;
        }
        case 14: {  // P
            QFont f(QStringLiteral("Segoe UI"));
            f.setPixelSize(std::max(1, static_cast<int>(std::lround(10.5 * k))));
            f.setWeight(QFont::ExtraBold);
            painter->setFont(f);
            painter->drawText(QRectF(-9.0 * k, -9.0 * k, 18.0 * k, 18.0 * k), Qt::AlignCenter, QStringLiteral("P"));
            break;
        }
        case 15: {  // Medical +
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(255, 255, 255));
            painter->drawRoundedRect(QRectF(-1.5 * k, -4.8 * k, 3.0 * k, 9.6 * k), 0.7 * k, 0.7 * k);
            painter->drawRoundedRect(QRectF(-4.8 * k, -1.5 * k, 9.6 * k, 3.0 * k), 0.7 * k, 0.7 * k);
            break;
        }
        case 11: {  // Dining
            painter->drawLine(QPointF(-2.6 * k, -4.2 * k), QPointF(-2.6 * k, 4.2 * k));
            painter->drawLine(QPointF(-4.2 * k, -4.2 * k), QPointF(-4.2 * k, -1.0 * k));
            painter->drawLine(QPointF(-1.0 * k, -4.2 * k), QPointF(-1.0 * k, -1.0 * k));
            painter->drawLine(QPointF(-4.2 * k, -1.0 * k), QPointF(-1.0 * k, -1.0 * k));
            painter->drawLine(QPointF(2.6 * k, -0.4 * k), QPointF(2.6 * k, 4.2 * k));
            painter->setBrush(QColor(255, 255, 255));
            painter->drawEllipse(QPointF(2.6 * k, -2.6 * k), 1.8 * k, 2.0 * k);
            break;
        }
        case 12: {  // Cafe
            painter->drawRoundedRect(QRectF(-4.0 * k, -2.4 * k, 6.0 * k, 5.2 * k), 1.1 * k, 1.1 * k);
            painter->drawArc(QRectF(0.8 * k, -1.5 * k, 3.0 * k, 3.2 * k), -90 * 16, 180 * 16);
            painter->drawLine(QPointF(-4.5 * k, 3.9 * k), QPointF(3.0 * k, 3.9 * k));
            break;
        }
        case 13: {  // Shop
            painter->drawRoundedRect(QRectF(-4.0 * k, -1.5 * k, 8.0 * k, 5.8 * k), 1.0 * k, 1.0 * k);
            painter->drawArc(QRectF(-2.2 * k, -4.3 * k, 4.4 * k, 4.8 * k), 0, 180 * 16);
            break;
        }
        case 3:
        case 16: {  // Library / ReadingRoom
            painter->drawLine(QPointF(0.0, -3.3 * k), QPointF(0.0, 3.8 * k));
            painter->drawLine(QPointF(0.0, -3.3 * k), QPointF(-4.4 * k, -2.4 * k));
            painter->drawLine(QPointF(-4.4 * k, -2.4 * k), QPointF(-4.4 * k, 3.2 * k));
            painter->drawLine(QPointF(-4.4 * k, 3.2 * k), QPointF(0.0, 3.8 * k));
            painter->drawLine(QPointF(0.0, -3.3 * k), QPointF(4.4 * k, -2.4 * k));
            painter->drawLine(QPointF(4.4 * k, -2.4 * k), QPointF(4.4 * k, 3.2 * k));
            painter->drawLine(QPointF(4.4 * k, 3.2 * k), QPointF(0.0, 3.8 * k));
            break;
        }
        case 17: {  // Courier
            painter->drawRoundedRect(QRectF(-4.2 * k, -3.4 * k, 8.4 * k, 6.8 * k), 1.0 * k, 1.0 * k);
            painter->drawLine(QPointF(-4.2 * k, -0.7 * k), QPointF(4.2 * k, -0.7 * k));
            painter->drawLine(QPointF(0.0, -3.4 * k), QPointF(0.0, -0.7 * k));
            break;
        }
        case 18: {  // Transit
            painter->drawRoundedRect(QRectF(-4.0 * k, -4.0 * k, 8.0 * k, 6.8 * k), 1.3 * k, 1.3 * k);
            painter->drawLine(QPointF(-3.8 * k, -0.3 * k), QPointF(3.8 * k, -0.3 * k));
            painter->setBrush(QColor(255, 255, 255));
            painter->drawEllipse(QPointF(-2.1 * k, 1.4 * k), 0.8 * k, 0.8 * k);
            painter->drawEllipse(QPointF(2.1 * k, 1.4 * k), 0.8 * k, 0.8 * k);
            break;
        }
        case 2:
        case 4: {  // Teaching / Building
            painter->drawRoundedRect(QRectF(-3.6 * k, -3.8 * k, 7.2 * k, 7.6 * k), 0.9 * k, 0.9 * k);
            painter->drawLine(QPointF(-1.4 * k, -1.6 * k), QPointF(-1.4 * k, -1.2 * k));
            painter->drawLine(QPointF(1.4 * k, -1.6 * k), QPointF(1.4 * k, -1.2 * k));
            painter->drawLine(QPointF(-1.4 * k, 1.2 * k), QPointF(-1.4 * k, 1.6 * k));
            painter->drawLine(QPointF(1.4 * k, 1.2 * k), QPointF(1.4 * k, 1.6 * k));
            break;
        }
        case 1:
        case 19:
        default: {  // Attraction / Star diamond
            QPolygonF diamond;
            diamond << QPointF(0.0, -4.4 * k) << QPointF(4.0 * k, 0.0)
                    << QPointF(0.0, 4.4 * k) << QPointF(-4.0 * k, 0.0);
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(255, 255, 255));
            painter->drawPolygon(diamond);
            break;
        }
    }
    painter->restore();
}

void MapRenderer::drawLabels(QPainter* painter, const VectorTile& tile, const QTransform& t) const {
    // 收集本瓦片注记并按 rank 升序（rank 小 = 更重要）
    struct Item {
        QPointF screen;
        QString text;
        int rank;
        int icon;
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
        it.icon = f.props.value(QStringLiteral("icon"), 0).toInt();
        it.facility = (it.rank >= 5 || it.icon >= 10);
        if (it.facility && !showFacilityIcons_ && !showFacilityLabels_) continue;
        if (it.text.isEmpty() && it.icon <= 0) continue;
        items.append(it);
    }
    std::sort(items.begin(), items.end(),
              [](const Item& a, const Item& b) { return a.rank < b.rank; });

    painter->save();
    for (const Item& it : items) {
        const bool drawIcon = (it.icon > 0) && (!it.facility || showFacilityIcons_);
        const double iconRadiusPx = it.facility ? 8.6 : 7.0;
        if (drawIcon) {
            drawVectorIconBadge(painter, it.screen, it.icon, iconRadiusPx);
        }

        // 服务设施默认只画矢量图标，勾选「显示设施标签」后才同时排布文字胶囊
        if (it.facility && !showFacilityLabels_) continue;
        if (it.text.isEmpty()) continue;

        const double fontPx = it.facility ? style_.facilityLabelPx : style_.labelPx;
        QFont font(QStringLiteral("Microsoft YaHei UI"));
        font.setPixelSize(std::max(1, static_cast<int>(std::lround(px(fontPx)))));
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF fm(font);
        const QRectF textRect = fm.boundingRect(it.text);
        const double pad = px(style_.labelPaddingPx);
        const double boxW = textRect.width() + pad * 2.0;
        const double boxH = textRect.height() + pad * 1.4;
        // 有矢量图标时，胶囊向右避开图标半径，保持清晰间距
        const double offsetX = drawIcon ? px(iconRadiusPx + 3.5) : px(4.0);
        QRectF box(it.screen.x() + offsetX, it.screen.y() - boxH * 0.5, boxW, boxH);
        if (!tryPlaceLabel(box)) continue;

        QPainterPath pill;
        pill.addRoundedRect(box, px(4.0), px(4.0));
        painter->setPen(QPen(style_.labelBorder, px(0.8)));
        painter->setBrush(style_.labelBg);
        painter->drawPath(pill);

        painter->setFont(font);
        painter->setPen(style_.labelText);
        painter->drawText(box.adjusted(pad, 0, -pad, 0), Qt::AlignVCenter | Qt::AlignLeft, it.text);
        ++laidOutLabels_;
    }
    painter->restore();
}

}  // namespace travel::ui
