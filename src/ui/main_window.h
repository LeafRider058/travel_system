// src/ui/main_window.h
// 主窗口：站点选择 / 时间轴 / 度量选择 / 单点与多点路径规划 / 算法对比
#pragma once

#include <QMainWindow>

#include "services/route_service.h"

class MapView;
class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QSlider;
class QSpinBox;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    void runDemo();  // 自动选点并规划，用于演示与截图自检
    void setMapLayer(int modeIndex);  // 0=高德平面图, 1=高德卫星图, 2=纯路网
    bool selectSiteByKeyword(const QString& keyword);  // 跨模块联动：按名称关键字定位景区/校园
    void focusAttraction(const QString& name,
                         const QString& region,
                         double wgsLat,
                         double wgsLon,
                         bool isCampus);  // 精准定位应用一中任意 459 个真实景点（WGS-84 -> GCJ-02）

private slots:
    void onSiteChanged(int index);
    void onRoadLayerStitched(const QImage& stitchedRoadLayer, double metersPerPx, int siteIndex);
    void onTimeChanged(int tenthHours);
    void onMapClicked(int nodeId);
    void planSingleRoute();
    void planRoundTrip();
    void runAlgorithmCompare();
    void runBatchBenchmark();
    void clearSelection();
    void useSelectedPoiAsTarget();

private:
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

    ts::RouteService service_;
    MapView* map_ = nullptr;
    QComboBox* siteCombo_ = nullptr;
    QSlider* timeSlider_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QComboBox* metricCombo_ = nullptr;
    QComboBox* tspCombo_ = nullptr;
    QComboBox* routerCombo_ = nullptr;
    QListWidget* poiList_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QLabel* originLabel_ = nullptr;
    QLabel* destLabel_ = nullptr;
    QLabel* etaTitleLabel_ = nullptr;
    QLabel* etaTimeLabel_ = nullptr;
    QLabel* etaDistLabel_ = nullptr;
    QLabel* etaMetaLabel_ = nullptr;
    QLabel* etaSeqLabel_ = nullptr;
    QLabel* tileStatusLabel_ = nullptr;
    class QPushButton* layer2dBtn_ = nullptr;
    class QPushButton* layerSatBtn_ = nullptr;
    class QPushButton* layerVecBtn_ = nullptr;
    class QCheckBox* labelCheck_ = nullptr;
    class QCheckBox* roadOverlayCheck_ = nullptr;
    bool pendingDemoAfterExtract_ = false;
};
