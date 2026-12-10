// src/ui/local_tile_source.h
// 本地矢量瓦片图层：一个 QGraphicsItem，负责把若干张 VectorTile 画进场景。
//
// 功能：作为 MapView 的底图图层，在 paint() 中按当前视图变换现画矢量几何。
//       线宽、字号以屏幕像素表示，因此放大后不膨胀；每帧重新栅格化，永不像素化。
// 时间复杂度：paint() 为 O(当前可见瓦片要素数)。
// 空间复杂度：O(可见瓦片数 × 每片要素数)。
// 边界条件：
//   - 无数据源或世界矩形为空时不绘制；
//   - 瓦片缺失（parse 或生成失败）时跳过该瓦片，其余照画（降级策略见 refreshTiles）。
#pragma once

#include <QGraphicsItem>
#include <QHash>
#include <QTransform>
#include <QVector>

#include "map_renderer.h"
#include "map_style.h"
#include "tile_source.h"
#include "vector_tile.h"

namespace travel::ui {

class LocalTileLayer : public QGraphicsItem {
public:
    explicit LocalTileLayer(QGraphicsItem* parent = nullptr);

    void setTileSource(TileSource* source) { source_ = source; }
    void setWorldRect(const QRectF& rect);
    void setStyle(const MapStyle& style);
    const MapStyle& style() const { return renderer_.style(); }

    // 按当前视图缩放换层：若所需层级变化或可见区超出已加载范围则重新拉取瓦片
    // viewScale = 场景单位 -> 屏幕像素的比例
    void refreshTiles(double viewScale, const QRectF& visibleSceneRect);
    void invalidateTiles();

    void setRoadColorFn(std::function<QColor(const TileFeature&)> fn) {
        renderer_.setRoadColorFn(std::move(fn));
    }
    void setFacilityLabelsVisible(bool visible);
    void setFacilityIconsVisible(bool visible);
    void setLanduseVisible(bool visible);
    void setLabelsVisible(bool visible);
    void setRoadVisible(bool visible);
    int activeZoom() const { return activeZoom_; }
    int loadedTileCount() const { return tiles_.size(); }

    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;

    // 场景坐标 -> 瓦片局部坐标 的互逆变换（供拾取/调试使用）
    QTransform tileToScene(int zoom, int tx, int ty) const;

private:
    struct LoadedTile {
        VectorTile tile;
        int zoom = 0;
        int tx = 0;
        int ty = 0;
    };

    void reloadTiles(double viewScale, const QRectF& visibleSceneRect);
    void collectVisible(int zoom, const QRectF& visibleSceneRect);

    TileSource* source_ = nullptr;
    QRectF worldRect_;
    QRectF loadedRect_;
    MapRenderer renderer_;
    QVector<LoadedTile> tiles_;
    QHash<QString, int> tileIndex_;
    int activeZoom_ = -1;
    bool labelsVisible_ = true;
    bool roadsVisible_ = true;
    bool landuseVisible_ = true;
};

}  // namespace travel::ui
