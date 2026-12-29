// src/ui/main_window.h
// 主窗口：站点选择 / 时间轴 / 度量选择 / 单点与多点路径规划 / 算法对比
#pragma once

#include <QMainWindow>
#include <QString>

#include "services/itinerary_agent.h"
#include "services/route_service.h"

class MapView;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;
class QVBoxLayout;
class QWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    void runDemo();  // 自动选点并规划，用于演示与截图自检
    void applyZoomSteps(int steps);  // 以视图中心为锚点连续放大/缩小，用于多层级自检
    void setMapLayer(int modeIndex);  // 0=高德平面图, 1=高德卫星图, 2=纯路网
    void setMetricStrategy(int index);  // 0=最短距离, 1=实时最快(步行), 2=混合交通最快
    void setClockHours(double hours);   // 设定时间轴小时数（0.0 ~ 23.9）
    bool selectSiteByKeyword(const QString& keyword);  // 跨模块联动：按名称关键字定位景区/校园
    // 演示 / 验收：把「当前地区」切到指定城市（空串=全部地区），返回是否命中
    bool selectRegion(const QString& region);
    void focusAttraction(const QString& name,
                         const QString& region,
                         double wgsLat,
                         double wgsLon,
                         bool isCampus);  // 精准定位应用一中任意 459 个真实景点（WGS-84 -> GCJ-02）
    // 由 AI 对话页「可执行行程 Agent」一键投射完整行程到实景地图
    bool applyAgentPlan(const ts::ItineraryConstraints& constraints,
                        int siteIndex,
                        double departHour,
                        int metricIndex,
                        ts::NodeId startNode,
                        const ts::ArrayList<ts::NodeId>& waypoints,
                        const ts::ArrayList<ts::NodeId>& fullPath,
                        const ts::ArrayList<uint8_t>& fullModes,
                        double totalDistance,
                        double totalTravelSeconds,
                        const QString& title,
                        const QString& meta,
                        const QString& seqText);

private slots:
    void onSiteChanged(int index);
    void onRoadLayerStitched(const QImage& stitchedRoadLayer, double metersPerPx,
                             const QPointF& worldOrigin, int siteIndex);
    void onTimeChanged(int tenthHours);
    void onMapClicked(int nodeId);
    void planSingleRoute();
    void planRoundTrip();
    void runAlgorithmCompare();
    void runBatchBenchmark();
    void clearSelection();
    void useSelectedPoiAsTarget();

private:
    void planSingleRouteInternal(bool quiet);
    void planRoundTripInternal(bool quiet);
    void updateMetricComboLabels();
    void buildUi();
    void refreshPoiList();
    void refreshStatus();
    void refreshRoutePinsCard();
    void updateEtaCard(const QString& title,
                       const QString& timeText,
                       const QString& distText,
                       const QString& metaText,
                       const QString& seqText);
    void log(const QString& text);
    double clockSeconds() const;
    ts::Metric currentMetric() const;
    ts::TspAlgorithm currentTsp() const;

    // --- 起终点可编辑 / 地图拾取 / 撤销 ---
    void rebuildPlaceLists();                                  // 用当前园区的 POI 填充起终点下拉候选
    ts::NodeId resolvePlace(const QString& text) const;         // 地点名 -> 节点号（模糊匹配）
    void applyPlaceFromCombo(int which);                        // which: 1=起点 2=终点
    void beginPick(int mode);                                   // 1=拾取起点 2=拾取终点
    void endPick();
    void commitSelection(ts::NodeId start,
                         const ts::ArrayList<ts::NodeId>& targets);  // 记录历史并落图
    void undoSelection();
    void addWaypoint(ts::NodeId nodeId);

    // --- 空状态热门路线 ---
    void refreshQuickRoutes();
    void applyQuickRoute(int index);
    void updateEmptyState();

    // --- 分步路段 ---
    void refreshStepsList(const ts::ArrayList<ts::NodeId>& path,
                          const ts::ArrayList<uint8_t>* modes);
    void setStepsExpanded(bool expanded);

    // --- 园区切换（按地区过滤）---
    void rebuildSiteRegionCombo();                              // 从 220 个园区汇总城市目录
    void rebuildSiteCombo(int keepSiteIndex);                   // 按当前地区重填园区下拉（itemData=站点号）
    void activateSiteFromCombo();                               // 手动触发一次站点加载（组合框信号被临时屏蔽时用）

    ts::RouteService service_;
    MapView* map_ = nullptr;
    QComboBox* siteRegionCombo_ = nullptr;
    QComboBox* siteCombo_ = nullptr;
    QSlider* timeSlider_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QComboBox* metricCombo_ = nullptr;
    QComboBox* tspCombo_ = nullptr;
    QComboBox* routerCombo_ = nullptr;
    QListWidget* poiList_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QComboBox* originCombo_ = nullptr;
    QComboBox* destCombo_ = nullptr;
    QPushButton* originPickBtn_ = nullptr;
    QPushButton* destPickBtn_ = nullptr;
    QPushButton* undoBtn_ = nullptr;
    QLabel* pickBanner_ = nullptr;
    QLabel* etaTitleLabel_ = nullptr;
    QLabel* etaTimeLabel_ = nullptr;
    QLabel* etaDistLabel_ = nullptr;
    QLabel* etaMetaLabel_ = nullptr;
    QLabel* etaSeqLabel_ = nullptr;
    QLabel* tileStatusLabel_ = nullptr;
    QWidget* quickBox_ = nullptr;
    QVBoxLayout* quickLayout_ = nullptr;
    QToolButton* stepsToggle_ = nullptr;
    QListWidget* stepsList_ = nullptr;
    class QPushButton* layer2dBtn_ = nullptr;
    class QPushButton* layerSatBtn_ = nullptr;
    class QPushButton* layerVecBtn_ = nullptr;
    class QCheckBox* labelCheck_ = nullptr;
    class QCheckBox* roadOverlayCheck_ = nullptr;
    class QCheckBox* instantBoardCheck_ = nullptr;

    struct PinSnapshot {
        ts::NodeId start = ts::kInvalidNode;
        ts::ArrayList<ts::NodeId> targets;
    };
    ts::ArrayList<PinSnapshot> history_;

    struct QuickRoute {
        ts::NodeId start = ts::kInvalidNode;
        ts::NodeId dest = ts::kInvalidNode;
        double meters = 0.0;
        double seconds = 0.0;
    };
    ts::ArrayList<QuickRoute> quickRoutes_;

    enum class LastPlanKind { None, Single, RoundTrip };
    LastPlanKind lastPlanKind_ = LastPlanKind::None;
    int pickMode_ = 0;        // 0=普通点击 1=等待起点 2=等待终点
    bool hasPlanned_ = false; // 是否已出过路线（控制空状态卡）
    bool syncingPins_ = false;  // 程序回填起终点文本时抑制信号
    bool pendingDemoAfterExtract_ = false;

    // 当前从 AI 行程 Agent 投射的约束（高德真实路网异步提取完成后自动重算并刷新，防止清屏）
    bool hasActiveAgentPlan_ = false;
    int activeAgentSiteIndex_ = -1;
    ts::ItineraryConstraints activeAgentConstraints_;
};
