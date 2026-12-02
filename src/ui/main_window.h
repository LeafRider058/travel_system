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

private slots:
    void onSiteChanged(int index);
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
    class QCheckBox* labelCheck_ = nullptr;
};
