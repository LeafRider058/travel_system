// src/ui/map_view.h
// 真实高德瓦片地图 + 矢量路网叠加视图：支持高德平面图 / 高德卫星图 / 纯路网切换
#pragma once

#include <QColor>
#include <QGraphicsView>
#include <QList>
#include <QRectF>
#include <QString>

#include "services/route_service.h"

class QGraphicsPixmapItem;
class QGraphicsScene;
class QNetworkAccessManager;

enum class MapLayerMode {
    Amap2D = 0,         // 高德真实平面图
    AmapSatellite = 1,  // 高德真实卫星图 + 路网地名标注
    Schematic = 2       // 离线矢量底图
};

class MapView : public QGraphicsView {
    Q_OBJECT

public:
    explicit MapView(QWidget* parent = nullptr);

    void setService(const ts::RouteService* service);
    void rebuild();                              // 站点切换后重建场景
    void updateCongestion(double clockSeconds);  // 时间轴变化后重着色
    void showSinglePath(const ts::ArrayList<ts::NodeId>& path);
    void showRoundTripPath(const ts::ArrayList<ts::NodeId>& path);
    void clearOverlay();
    void setStart(ts::NodeId node);
    void setTargets(const ts::ArrayList<ts::NodeId>& targets);
    ts::NodeId start() const { return start_; }
    const ts::ArrayList<ts::NodeId>& targets() const { return targets_; }
    void fitAll();
    void zoomIn();
    void zoomOut();
    void setFacilityLabelsVisible(bool visible);
    void setLayerMode(MapLayerMode mode);
    MapLayerMode layerMode() const { return layerMode_; }
    void setRoadOverlayVisible(bool visible);

signals:
    void nodeClicked(int nodeId);
    void tileStatusChanged(const QString& status);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void drawBackdrop();
    void loadRealMapTiles();
    void fetchSingleTile(const QString& layerKey,
                         const QString& url,
                         int tx,
                         int ty,
                         int zoom,
                         QGraphicsPixmapItem* targetItem,
                         int gen);
    void drawRoads();
    void drawNodes();
    void drawSelection();
    void drawRouteRibbon(const ts::ArrayList<ts::NodeId>& path,
                         const QColor& coreColor,
                         const QColor& haloColor);
    QColor roadColor(double congestion) const;

    const ts::RouteService* service_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QNetworkAccessManager* net_ = nullptr;
    QList<QGraphicsItem*> tileItems_;
    QList<QGraphicsItem*> selectionItems_;
    QList<QGraphicsItem*> pathItems_;
    QList<QGraphicsItem*> roadItems_;     // 下标与 edgeId 一致
    QList<QGraphicsItem*> roadCasingItems_;
    ts::NodeId start_ = ts::kInvalidNode;
    ts::ArrayList<ts::NodeId> targets_;
    double clock_ = 8 * 3600.0;
    double minX_ = 0.0;
    double minY_ = 0.0;
    double maxX_ = 1.0;
    double maxY_ = 1.0;
    QRectF mapBounds_;
    bool needsFit_ = true;
    bool showFacilityLabels_ = false;
    bool showRoadOverlay_ = true;
    MapLayerMode layerMode_ = MapLayerMode::Amap2D;
    int tileGen_ = 0;
    int pendingTiles_ = 0;
    int loadedTiles_ = 0;
};
