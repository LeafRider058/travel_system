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

class QFrame;
class QGraphicsPixmapItem;
class QGraphicsRectItem;
class QGraphicsScene;
class QKeyEvent;
class QLabel;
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
    // 真实路网提取完成并替换 service_->graph() 后调用：刷新矢量瓦片、适配新世界矩形并重绘叠加层
    void onGraphReplaced();
    // 偏远景点无高德路网覆盖、明确回退为示意路网时放行显示
    void acceptFallbackGraph();
    void updateCongestion(double clockSeconds);  // 时间轴变化后重着色
    void showSinglePath(const ts::ArrayList<ts::NodeId>& path,
                        const ts::ArrayList<uint8_t>& modes = {},
                        bool multimodalHighlight = false);
    void showRoundTripPath(const ts::ArrayList<ts::NodeId>& path,
                           const ts::ArrayList<uint8_t>& modes = {},
                           bool multimodalHighlight = false);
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

    // 主题切换后重画整张地图（底图是自绘的，不受 QSS 换算器覆盖）
    void applyTheme();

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
    bool isCampusTarget() const;
    bool roadGraphReady() const;

signals:
    void nodeClicked(int nodeId);
    void facilitySetAsStart(int nodeId);
    void facilitySetAsEnd(int nodeId);
    void facilityAddWaypoint(int nodeId);
    void tileStatusChanged(const QString& status);
    // worldOrigin：拼图左上角在世界坐标中的位置。提取出的节点坐标以拼图左上角为原点，
    // 必须加上这个偏移才能与卫星/平面瓦片落在同一坐标系里。
    void roadLayerStitched(const QImage& stitchedRoadLayer, double metersPerPx,
                           const QPointF& worldOrigin, int siteIndex);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    // 为 sceneRect 留出充足的平移缓冲，避免放大后拖动碰到紧贴路网/初始网格的硬边界卡住；
    // fitAll() 仍按紧凑的 mapBounds_ 适配视野。
    QRectF panSceneRect(const QRectF& bounds) const;
    // 命中测试：返回视口坐标下最近的可选节点，没有则 kInvalidNode
    int hitTestNode(const QPoint& viewportPos) const;
    int hitTestFacility(const QPoint& viewportPos) const;
    void initFacilityCard();
    void updateFacilityCardTheme();
    void repositionFacilityCard();
    void showFacilityDetail(int nodeId);
    void hideFacilityDetail();
    void updateFacilityHighlight();
    void syncVectorLabelsToTileSource();
    // 统一读取当前站点/自定义目标的 GCJ-02 经纬度、基准缩放层级与标准景区网格尺寸，
    // 避免各处混用 WGS-84/GCJ-02 纬度或产生平面图/卫星图/路网图裁剪框不一致
    bool currentSiteGeo(double& gcjLat, double& gcjLon, int& baseZoom) const;
    bool currentSiteGeo(double& gcjLat, double& gcjLon, int& baseZoom,
                        int& gridX, int& gridY) const;
    void updateViewportCursor();
    void drawBackdrop();
    void loadRealMapTiles();
    // 只下载「高德纯路网」图层用于提取真实道路骨架，不生成任何可见底图瓦片。
    // 矢量底图模式下仍需要它，否则真实街道提取功能会失效。
    void loadRoadSkeletonOnly();
    // 高德平面图模式：下载同网格真实高德 2D 平面图瓦片（webrd0x style=8），
    // 提取真实地理分布的湖泊、绿地、广场与建筑轮廓多边形喂给 TileSource。
    void loadRealLanduseOnly();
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
    // 当前路网内容的身份标识：站点号，或「★实时定位」的递增序号。
    // 图对象地址在站点切换时不变，必须靠它让瓦片缓存失效。
    int currentGraphKey() const;
    void drawFocusLandmark();
    void drawSelection();
    // 卫星图影像金字塔：按当前视图比例换算目标瓦片层级并重载。
    // 影像本身不可矢量化，只能靠换更高层级的瓦片提升清晰度。
    void refreshRasterTiles();
    // 子瓦片缺失（高德返回「无影像」占位图）时向上递归取父瓦片裁切放大，
    // 即标准金字塔降级：宁愿用一层的模糊影像，也不能留空白。
    void fetchSatelliteAncestor(int zoom, int tx, int ty, int gx, int gy,
                                QGraphicsPixmapItem* targetItem, int gen, int depth);
    void drawRouteRibbon(const ts::ArrayList<ts::NodeId>& path,
                         const QColor& coreColor,
                         const QColor& haloColor,
                         const ts::ArrayList<uint8_t>& modes = {},
                         bool multimodalHighlight = false);
    // 用已缓存的路线重新生成缎带图元。缩放/换级后叠加层会被整体重建，
    // 若不重新画一遍路线就会「一缩放路线就消失」。
    void redrawCachedRoute();
    QColor roadColor(double congestion) const;

    const ts::RouteService* service_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QNetworkAccessManager* net_ = nullptr;
    QGraphicsItem* backdropItem_ = nullptr;
    QList<QGraphicsItem*> tileItems_;
    QList<QGraphicsItem*> nodeItems_;
    QGraphicsItem* facilityHighlightItem_ = nullptr;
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
    QRectF geoWorldRect_;  // 当前站点的完整地理景区框（与高德 2D/卫星/路网三图层严格同源）
    QPointF focusScenePos_;
    bool hasFocusPos_ = false;
    bool customGeoActive_ = false;
    bool customGeoIsCampus_ = false;
    QString customGeoName_;
    double customGcjLat_ = 0.0;
    double customGcjLon_ = 0.0;
    int customGeoZoom_ = 16;
    QImage stitchedRoadImage_;
    int stitchedRoadDone_ = 0;
    int stitchedRoadTotal_ = 0;
    // 拼图网格原点（世界坐标）与每像素米数：与瓦片同源，供路网对齐使用。
    QPointF stitchedRoadOrigin_{0.0, 0.0};
    double stitchedRoadMpp_ = 0.0;
    int extractedKey_ = -1;
    int stitchedRoadKey_ = -1;
    int roadGen_ = 0;
    QImage stitchedLanduseImage_;
    int stitchedLanduseDone_ = 0;
    int stitchedLanduseTotal_ = 0;
    double stitchedLanduseMpp_ = 0.0;
    int extractedLanduseKey_ = -1;
    int stitchedLanduseKey_ = -1;
    int landuseGen_ = 0;
    bool fallbackGraphAccepted_ = false;
    int customExtractCounter_ = 10000;
    bool userZoomed_ = false;
    bool showFacilityLabels_ = false;
    bool showRoadOverlay_ = true;
    int pickMode_ = 0;

    // 点击 vs 拖动判定（按下只记录，抬起再决定是选点还是平移）
    QPoint pressPos_;
    QPoint lastPanPos_;
    int pressedNode_ = -1;
    int pressedFacility_ = -1;
    bool leftPressed_ = false;
    bool panning_ = false;
    int selectedFacilityNode_ = ts::kInvalidNode;
    QFrame* facilityCard_ = nullptr;
    QLabel* facIconBadge_ = nullptr;
    QLabel* facTitleLabel_ = nullptr;
    QLabel* facCategoryBadge_ = nullptr;
    QLabel* facMetaLabel_ = nullptr;
    QLabel* facHoursLabel_ = nullptr;
    QLabel* facDescLabel_ = nullptr;
    QLabel* facCoordLabel_ = nullptr;
    MapLayerMode layerMode_ = MapLayerMode::Amap2D;
    int tileGen_ = 0;
    int pendingTiles_ = 0;
    int loadedTiles_ = 0;

    // ---- 路线状态（供缩放后重绘，问题：路线在缩放后消失）----
    // 保存最近一次要显示的路线，使 refreshZoomDependentOverlays() 能重建缎带。
    ts::ArrayList<ts::NodeId> routePath_;
    ts::ArrayList<uint8_t> routeModes_;
    bool routeMultimodal_ = false;
    QColor routeCore_ = QColor(22, 119, 255);
    QColor routeHalo_ = QColor(22, 119, 255, 85);
    bool hasRoute_ = false;

    // ---- 卫星影像金字塔状态 ----
    int rasterBaseZoom_ = 16;        // 站点默认层级（也是金字塔下界）
    int activeRasterZoom_ = -1;      // 当前已加载的影像层级，-1 表示未加载
    QPointF rasterAnchorScene_;      // 站点中心所在的场景坐标，换级时保持不变
    bool rasterAnchorSet_ = false;   // 锚点是否已按基准层级确定
    double rasterBaseCellW_ = 0.0;   // 基准层级下 256px 瓦片对应的场景宽度
    double rasterBaseFracX_ = 0.0;   // 站点中心在基准层级上的分数瓦片坐标
    double rasterBaseFracY_ = 0.0;
    QRectF rasterTileWorld_;         // 最近一次影像网格覆盖的场景范围
    void layoutRasterGrid(int zoom, bool feedExtractor);

    // ---- 真实景点经纬度投影基准（供同步地点写入 VectorTile）----
    int poiBaseZoom_ = 16;
    int poiBaseStartX_ = 0;
    int poiBaseStartY_ = 0;
    double poiBaseCellW_ = 0.0;
    bool poiBaseReady_ = false;

    // ---- 矢量瓦片底图状态 ----
    travel::ui::TileSource tileSource_;        // 矢量瓦片数据源（内存/磁盘/即时生成）
    travel::ui::LocalTileLayer* vectorLayer_ = nullptr;  // 场景里的矢量图层
    int activeTileZoom_ = -1;                  // 当前已加载的瓦片层级，-1 表示未加载
    int graphRevision_ = 0;                    // 路网内容版本（真实提取替换示意路网时递增）
    int lastSyncedNodes_ = -1;
    int lastSyncedEdges_ = -1;
};
