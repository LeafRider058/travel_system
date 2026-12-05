// src/ui/map_view.h
// 真实高德瓦片地图 + 基于真实地图像素智能提取的路网叠加视图
#pragma once

#include <QColor>
#include <QGraphicsView>
#include <QImage>
#include <QList>
#include <QRectF>
#include <QString>

#include "local_tile_source.h"
#include "services/route_service.h"
#include "tile_source.h"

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
    void rebuild();                              // 站点或图层切换后重建场景
    void redrawGraphOverlay();                   // 仅重绘路网/节点/选点（保留已加载瓦片）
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

    // 拾取模式：0=普通（点地图即追加途经点） 1=等待起点 2=等待终点
    // 进入拾取模式后光标变十字，且点击吸附半径放宽到 60px，避免点不准
    void setPickMode(int mode);
    int pickMode() const { return pickMode_; }

    // 精准定位任意真实景点（自动执行 WGS-84 -> GCJ-02 纠偏并在精确像素位置高亮标注）
    void setCustomGeoTarget(const QString& name,
                            double lat,
                            double lon,
                            bool isCampus,
                            bool isWgs84 = true);
    void clearCustomGeoTarget();
    QPointF focusScenePos() const { return focusScenePos_; }
    QString focusLabel() const { return customGeoActive_ ? customGeoName_ : QString(); }

signals:
    void nodeClicked(int nodeId);
    void tileStatusChanged(const QString& status);
    void roadLayerStitched(const QImage& stitchedRoadLayer, double metersPerPx, int siteIndex);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    // 命中测试：返回视口坐标下最近的可选节点，没有则 kInvalidNode
    int hitTestNode(const QPoint& viewportPos) const;
    void updateViewportCursor();
    void drawBackdrop();
    void loadRealMapTiles();
    // 只下载「高德纯路网」图层用于提取真实道路骨架，不生成任何可见底图瓦片。
    // 矢量底图模式下仍需要它，否则真实街道提取功能会失效。
    void loadRoadSkeletonOnly();
    void fetchSingleTile(const QString& layerKey,
                         const QString& url,
                         int tx,
                         int ty,
                         int zoom,
                         int gx,
                         int gy,
                         bool feedExtractor,
                         QGraphicsPixmapItem* targetItem,
                         int gen);
    void clearGraphItems();
    void drawRoads();
    void drawNodes();

    // ---- 矢量瓦片底图 ----
    // 由当前视图变换推导所需 zoom 层级，并按需加载/生成对应层级瓦片。
    void refreshVectorTiles();
    void syncVectorWorld();
    // 叠加层（节点、图钉、路径）的实际场景范围：
    // 场景用 mapPoint(x,y)=(x,-y)，节点落在 y<=0 半平面，与 mapBounds_(0,0,W,H)
    // 并不重合，矢量瓦片必须以这个并集为世界矩形，否则所有要素都会被判定在片外。
    QRectF sceneWorldRect() const;
    // 缩放后重算按屏幕像素绘制的叠加层（节点、图钉、路径缎带）。
    void refreshZoomDependentOverlays();
    // 当前视图实际的缩放倍数（场景单位 -> 设备像素），用于把线宽/字号换算成屏幕像素。
    double viewScale() const;
    // 把「屏幕像素」换算成「场景单位」，即 px / viewScale()。
    double pxToScene(double px) const;
    // 是否处于矢量底图模式（Amap2D / Schematic）；卫星图仍是栅格，放大会模糊。
    bool vectorBaseActive() const;
    // 当前应取的瓦片层级：由屏幕上一个瓦片的目视宽度推导。
    int currentTileZoom() const;
    void drawFocusLandmark();
    void drawSelection();
    void drawRouteRibbon(const ts::ArrayList<ts::NodeId>& path,
                         const QColor& coreColor,
                         const QColor& haloColor);
    QColor roadColor(double congestion) const;

    const ts::RouteService* service_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QNetworkAccessManager* net_ = nullptr;
    QList<QGraphicsItem*> tileItems_;
    QList<QGraphicsItem*> nodeItems_;
    QList<QGraphicsItem*> focusItems_;
    QList<QGraphicsItem*> selectionItems_;
    QList<QGraphicsItem*> pathItems_;
    QList<QGraphicsItem*> roadItems_;
    QList<QGraphicsItem*> roadCasingItems_;
    ts::NodeId start_ = ts::kInvalidNode;
    ts::ArrayList<ts::NodeId> targets_;
    double clock_ = 8 * 3600.0;
    double metersPerPx_ = 2.0;
    QRectF mapBounds_;
    QPointF focusScenePos_;
    bool hasFocusPos_ = false;
    bool customGeoActive_ = false;
    QString customGeoName_;
    double customGcjLat_ = 0.0;
    double customGcjLon_ = 0.0;
    int customGeoZoom_ = 16;
    QImage stitchedRoadImage_;
    int stitchedRoadDone_ = 0;
    int stitchedRoadTotal_ = 0;
    int extractedKey_ = -1;
    int customExtractCounter_ = 10000;
    bool userZoomed_ = false;
    bool showFacilityLabels_ = false;
    bool showRoadOverlay_ = true;
    int pickMode_ = 0;

    // 点击 vs 拖动判定（按下只记录，抬起再决定是选点还是平移）
    QPoint pressPos_;
    QPoint lastPanPos_;
    int pressedNode_ = -1;
    bool leftPressed_ = false;
    bool panning_ = false;
    MapLayerMode layerMode_ = MapLayerMode::Amap2D;
    int tileGen_ = 0;
    int pendingTiles_ = 0;
    int loadedTiles_ = 0;

    // ---- 矢量瓦片底图状态 ----
    travel::ui::TileSource tileSource_;        // 矢量瓦片数据源（内存/磁盘/即时生成）
    travel::ui::LocalTileLayer* vectorLayer_ = nullptr;  // 场景里的矢量图层
    int activeTileZoom_ = -1;                  // 当前已加载的瓦片层级，-1 表示未加载
};
