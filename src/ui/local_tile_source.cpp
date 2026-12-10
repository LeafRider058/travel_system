// src/ui/local_tile_source.cpp
// 本地矢量瓦片图层实现。
#include "local_tile_source.h"

#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <algorithm>
#include <cmath>

namespace travel::ui {
namespace {
constexpr int kMaxTilesPerAxis = 8;  // 一屏最多加载 8x8 张瓦片，避免爆炸
}

LocalTileLayer::LocalTileLayer(QGraphicsItem* parent) : QGraphicsItem(parent) {
    setZValue(-10);
    setAcceptedMouseButtons(Qt::NoButton);
}

void LocalTileLayer::setWorldRect(const QRectF& rect) {
    if (worldRect_ == rect) return;
    prepareGeometryChange();
    worldRect_ = rect;
    invalidateTiles();
}

void LocalTileLayer::invalidateTiles() {
    tiles_.clear();
    tileIndex_.clear();
    loadedRect_ = QRectF();
    activeZoom_ = -1;
    update();
}

void LocalTileLayer::setStyle(const MapStyle& style) {
    renderer_.setStyle(style);
    update();
}

void LocalTileLayer::setFacilityLabelsVisible(bool visible) {
    // 注记层始终绘制；这里只控制「服务设施」级注记是否参与排布。
    renderer_.setShowFacilityLabels(visible);
    update();
}

void LocalTileLayer::setFacilityIconsVisible(bool visible) {
    renderer_.setShowFacilityIcons(visible);
    update();
}

void LocalTileLayer::setLanduseVisible(bool visible) {
    if (landuseVisible_ == visible) return;
    landuseVisible_ = visible;
    update();
}

void LocalTileLayer::setLabelsVisible(bool visible) {
    if (labelsVisible_ == visible) return;
    labelsVisible_ = visible;
    update();
}

void LocalTileLayer::setRoadVisible(bool visible) {
    if (roadsVisible_ == visible) return;
    roadsVisible_ = visible;
    update();
}

QRectF LocalTileLayer::boundingRect() const {
    if (worldRect_.isEmpty()) return QRectF();
    return worldRect_.adjusted(-worldRect_.width() * 0.05, -worldRect_.height() * 0.05,
                               worldRect_.width() * 0.05, worldRect_.height() * 0.05);
}

QTransform LocalTileLayer::tileToScene(int zoom, int tx, int ty) const {
    QTransform t;
    if (worldRect_.isEmpty()) return t;
    const int count = tileCountForZoom(zoom);
    const double tileW = worldRect_.width() / count;
    const double tileH = worldRect_.height() / count;
    const double sx = tileW / VectorTile::kExtent;
    const double sy = tileH / VectorTile::kExtent;
    t.translate(worldRect_.left() + tx * tileW, worldRect_.top() + ty * tileH);
    t.scale(sx, sy);
    return t;
}

void LocalTileLayer::refreshTiles(double viewScale, const QRectF& visibleSceneRect) {
    if (source_ == nullptr || worldRect_.isEmpty()) return;
    const int want = chooseTileZoom(worldRect_, viewScale);
    // 层级不变且已加载瓦片的实际覆盖范围已包含当前可见区（与世界矩形的交集）时不重载
    if (want == activeZoom_ && !tiles_.isEmpty() && !loadedRect_.isEmpty()) {
        const QRectF need = visibleSceneRect.isEmpty()
                                ? worldRect_
                                : visibleSceneRect.intersected(worldRect_);
        if (need.isEmpty() || loadedRect_.contains(need)) return;
    }
    reloadTiles(viewScale, visibleSceneRect);
}

void LocalTileLayer::reloadTiles(double viewScale, const QRectF& visibleSceneRect) {
    const int want = chooseTileZoom(worldRect_, viewScale);
    activeZoom_ = want;
    tiles_.clear();
    tileIndex_.clear();
    loadedRect_ = QRectF();
    collectVisible(want, visibleSceneRect);
    prepareGeometryChange();
    update();
}

void LocalTileLayer::collectVisible(int zoom, const QRectF& visibleSceneRect) {
    if (source_ == nullptr) return;
    const int count = tileCountForZoom(zoom);
    const double tileW = worldRect_.width() / count;
    const double tileH = worldRect_.height() / count;
    if (tileW <= 0.0 || tileH <= 0.0) return;

    const QRectF area = visibleSceneRect.isEmpty() ? worldRect_ : visibleSceneRect;
    int tx0 = static_cast<int>(std::floor((area.left() - worldRect_.left()) / tileW)) - 1;
    int tx1 = static_cast<int>(std::floor((area.right() - worldRect_.left()) / tileW)) + 1;
    int ty0 = static_cast<int>(std::floor((area.top() - worldRect_.top()) / tileH)) - 1;
    int ty1 = static_cast<int>(std::floor((area.bottom() - worldRect_.top()) / tileH)) + 1;
    tx0 = std::clamp(tx0, 0, count - 1);
    ty0 = std::clamp(ty0, 0, count - 1);
    tx1 = std::clamp(tx1, 0, count - 1);
    ty1 = std::clamp(ty1, 0, count - 1);
    if (tx1 - tx0 + 1 > kMaxTilesPerAxis) tx1 = tx0 + kMaxTilesPerAxis - 1;
    if (ty1 - ty0 + 1 > kMaxTilesPerAxis) ty1 = ty0 + kMaxTilesPerAxis - 1;

    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            VectorTile tile;
            bool fromDisk = false;
            bool fromMemory = false;
            if (!source_->tile(zoom, tx, ty, &tile, &fromDisk, &fromMemory)) continue;
            LoadedTile lt;
            lt.tile = tile;
            lt.zoom = zoom;
            lt.tx = tx;
            lt.ty = ty;
            tiles_.append(lt);
            tileIndex_.insert(QStringLiteral("%1_%2_%3").arg(zoom).arg(tx).arg(ty),
                              static_cast<int>(tiles_.size()) - 1);
            const QRectF tr(worldRect_.left() + tx * tileW, worldRect_.top() + ty * tileH,
                            tileW, tileH);
            loadedRect_ = loadedRect_.isEmpty() ? tr : loadedRect_.united(tr);
        }
    }
}

void LocalTileLayer::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) {
    Q_UNUSED(option);
    Q_UNUSED(widget);
    if (tiles_.isEmpty() || worldRect_.isEmpty()) return;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);

    // 「屏幕像素 -> 场景单位」的比例。QGraphicsItem::paint 里的 painter 已经
    // 带着「场景 -> 设备」变换，几何应继续按场景坐标交给它；
    // 线宽/字号由 MapRenderer 用这个比例换算，从而不随缩放膨胀。
    const double scale = painter->worldTransform().m11();
    renderer_.setViewScale(scale);
    renderer_.beginFrame();

    // 高德平面图柔和暖灰底色，与纯路网模式的灰白底板形成明显区分
    if (landuseVisible_) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(renderer_.style().background);
        painter->drawRect(worldRect_);

        // 第一阶段：按瓦片裁剪绘制区块底层（绿化带/公园/广场 -> 湖泊水系 -> 建筑楼房），
        // 保证跨瓦片的湖泊与绿地多边形在接缝处严丝合缝、不重复叠色。
        for (const LoadedTile& lt : tiles_) {
            const QTransform tileToSceneT = tileToScene(lt.zoom, lt.tx, lt.ty);
            const QRectF tileRectScene = tileToSceneT.mapRect(
                QRectF(0.0, 0.0, VectorTile::kExtent, VectorTile::kExtent));
            painter->save();
            painter->setClipRect(tileRectScene, Qt::IntersectClip);
            renderer_.drawLayer(painter, TileLayerId::Boundary, lt.tile, tileToSceneT);
            renderer_.drawLayer(painter, TileLayerId::Water, lt.tile, tileToSceneT);
            renderer_.drawLayer(painter, TileLayerId::Buildings, lt.tile, tileToSceneT);
            painter->restore();
        }
    }

    // 第二阶段：道路与注记叠加在区块与建筑之上，不被瓦片边界裁断文字
    for (const LoadedTile& lt : tiles_) {
        const QTransform tileToSceneT = tileToScene(lt.zoom, lt.tx, lt.ty);
        if (roadsVisible_) {
            renderer_.drawLayer(painter, TileLayerId::Roads, lt.tile, tileToSceneT);
        }
        if (labelsVisible_) {
            renderer_.drawLayer(painter, TileLayerId::Labels, lt.tile, tileToSceneT);
        }
    }
    painter->restore();

}

}  // namespace travel::ui
