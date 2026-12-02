// src/ui/main_window.cpp
#include "main_window.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QTextStream>
#include <QVBoxLayout>
#include <chrono>
#include <cmath>
#include <random>

#include "map_view.h"

namespace {
QString fmtTime(double seconds) {
    const int m = static_cast<int>(seconds) / 60;
    const int s = static_cast<int>(seconds) % 60;
    if (m >= 60) {
        return QStringLiteral("%1 小时 %2 分").arg(m / 60).arg(m % 60);
    }
    return QStringLiteral("%1 分 %2 秒").arg(m).arg(s);
}
QString fmtKm(double meters) { return QStringLiteral("%1 米").arg(meters, 0, 'f', 0); }
}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    service_.selectSite(0);
    buildUi();
    onSiteChanged(0);
    refreshStatus();
}

void MainWindow::buildUi() {
    setWindowTitle(QStringLiteral("个性化旅游系统 · 智能路网导航"));
    setMinimumSize(960, 640);
    resize(1280, 800);

    auto* wrapper = new QWidget(this);
    auto* wrapperLayout = new QVBoxLayout(wrapper);
    wrapperLayout->setContentsMargins(14, 12, 14, 12);
    wrapperLayout->setSpacing(10);

    // 顶部精简标题与快捷体验条
    auto* topBar = new QHBoxLayout();
    auto* headerTitle = new QLabel(QStringLiteral("景区 / 校园智能路网导航"), wrapper);
    headerTitle->setStyleSheet(QStringLiteral("font-size:18px; font-weight:800; color:#0f172a;"));
    topBar->addWidget(headerTitle);

    auto* headerHint = new QLabel(
        QStringLiteral("点击地图设置起点与途经点 · 滚轮缩放 · 拖动平移"), wrapper);
    headerHint->setStyleSheet(QStringLiteral("color:#64748b; font-size:12px; margin-left:8px;"));
    topBar->addWidget(headerHint);
    topBar->addStretch(1);

    auto* demoBtn = new QPushButton(QStringLiteral("一键体验示例路线"), wrapper);
    demoBtn->setProperty("role", QStringLiteral("accent"));
    demoBtn->setCursor(Qt::PointingHandCursor);
    connect(demoBtn, &QPushButton::clicked, this, &MainWindow::runDemo);
    topBar->addWidget(demoBtn);

    auto* fitBtn = new QPushButton(QStringLiteral("重置视角"), wrapper);
    fitBtn->setProperty("role", QStringLiteral("secondary"));
    fitBtn->setCursor(Qt::PointingHandCursor);
    topBar->addWidget(fitBtn);
    wrapperLayout->addLayout(topBar);

    auto* central = new QSplitter(Qt::Horizontal, wrapper);

    // ---------------- 左侧控制面板 ----------------
    auto* panel = new QWidget(central);
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(2, 2, 8, 2);
    panelLayout->setSpacing(10);

    // 站点
    auto* siteBox = new QGroupBox(QStringLiteral("① 选择景区 / 校园"), panel);
    auto* siteLayout = new QVBoxLayout(siteBox);
    siteCombo_ = new QComboBox(siteBox);
    for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
        const ts::SiteInfo info = ts::Dataset::siteInfo(i);
        siteCombo_->addItem(QStringLiteral("%1. %2（%3）")
                                .arg(i + 1, 3, 10, QLatin1Char('0'))
                                .arg(QString::fromStdString(info.name))
                                .arg(info.kind == ts::SiteKind::Campus ? QStringLiteral("校园")
                                                                       : QStringLiteral("景区")));
    }
    siteLayout->addWidget(siteCombo_);
    panelLayout->addWidget(siteBox);

    // 出行条件
    auto* condBox = new QGroupBox(QStringLiteral("② 出行条件与策略"), panel);
    auto* condLayout = new QVBoxLayout(condBox);
    timeLabel_ = new QLabel(condBox);
    timeLabel_->setStyleSheet(QStringLiteral("font-weight:600; color:#1e3a8a;"));
    timeSlider_ = new QSlider(Qt::Horizontal, condBox);
    timeSlider_->setRange(0, 239);  // 0.0h ~ 23.9h
    timeSlider_->setValue(80);      // 08:00
    condLayout->addWidget(timeLabel_);
    condLayout->addWidget(timeSlider_);

    auto* metricRow = new QHBoxLayout();
    metricRow->addWidget(new QLabel(QStringLiteral("优化目标："), condBox));
    metricCombo_ = new QComboBox(condBox);
    metricCombo_->addItem(QStringLiteral("最短距离"), static_cast<int>(ts::Metric::Distance));
    metricCombo_->addItem(QStringLiteral("最短时间（实时拥挤度）"), static_cast<int>(ts::Metric::Time));
    metricCombo_->addItem(QStringLiteral("混合交通最短时间"), static_cast<int>(ts::Metric::MultimodalTime));
    metricRow->addWidget(metricCombo_, 1);
    condLayout->addLayout(metricRow);

    auto* routerRow = new QHBoxLayout();
    routerRow->addWidget(new QLabel(QStringLiteral("单点算法："), condBox));
    routerCombo_ = new QComboBox(condBox);
    routerCombo_->addItem(QStringLiteral("Dijkstra（二叉堆）"), 0);
    routerCombo_->addItem(QStringLiteral("A*（欧氏启发）"), 1);
    routerRow->addWidget(routerCombo_, 1);
    condLayout->addLayout(routerRow);

    auto* tspRow = new QHBoxLayout();
    tspRow->addWidget(new QLabel(QStringLiteral("多点算法："), condBox));
    tspCombo_ = new QComboBox(condBox);
    tspCombo_->addItem(QStringLiteral("回溯+分支限界"), static_cast<int>(ts::TspAlgorithm::BranchAndBound));
    tspCombo_->addItem(QStringLiteral("状压DP(Held-Karp)"), static_cast<int>(ts::TspAlgorithm::HeldKarp));
    tspCombo_->addItem(QStringLiteral("最近邻+2-opt"), static_cast<int>(ts::TspAlgorithm::NearestNeighbor2Opt));
    tspRow->addWidget(tspCombo_, 1);
    condLayout->addLayout(tspRow);
    panelLayout->addWidget(condBox);

    // 选点
    auto* pickBox = new QGroupBox(QStringLiteral("③ 选点（点击地图或双击下方 POI）"), panel);
    auto* pickLayout = new QVBoxLayout(pickBox);
    auto* pickBtns = new QHBoxLayout();
    auto* clearBtn = new QPushButton(QStringLiteral("清空选点"), pickBox);
    clearBtn->setProperty("role", QStringLiteral("secondary"));
    auto* poiBtn = new QPushButton(QStringLiteral("设为途经点"), pickBox);
    poiBtn->setProperty("role", QStringLiteral("secondary"));
    pickBtns->addWidget(clearBtn);
    pickBtns->addWidget(poiBtn);
    pickLayout->addLayout(pickBtns);
    poiList_ = new QListWidget(pickBox);
    poiList_->setMaximumHeight(138);
    pickLayout->addWidget(poiList_);
    panelLayout->addWidget(pickBox);

    // 规划
    auto* runBox = new QGroupBox(QStringLiteral("④ 路径规划与算法对比"), panel);
    auto* runLayout = new QVBoxLayout(runBox);
    auto* planBtns = new QHBoxLayout();
    auto* singleBtn = new QPushButton(QStringLiteral("单点导航"), runBox);
    auto* tripBtn = new QPushButton(QStringLiteral("多点回路规划"), runBox);
    tripBtn->setProperty("role", QStringLiteral("purple"));
    planBtns->addWidget(singleBtn);
    planBtns->addWidget(tripBtn);
    runLayout->addLayout(planBtns);

    auto* cmpBtns = new QHBoxLayout();
    auto* cmpBtn = new QPushButton(QStringLiteral("对比 Dijkstra / A*"), runBox);
    cmpBtn->setProperty("role", QStringLiteral("secondary"));
    auto* benchBtn = new QPushButton(QStringLiteral("批量基准（200 次）"), runBox);
    benchBtn->setProperty("role", QStringLiteral("secondary"));
    cmpBtns->addWidget(cmpBtn);
    cmpBtns->addWidget(benchBtn);
    runLayout->addLayout(cmpBtns);
    panelLayout->addWidget(runBox);

    labelCheck_ = new QCheckBox(QStringLiteral("在地图上显示服务设施名称"), panel);
    labelCheck_->setChecked(false);
    panelLayout->addWidget(labelCheck_);
    connect(labelCheck_, &QCheckBox::toggled, this,
            [this](bool on) { map_->setFacilityLabelsVisible(on); });

    statusLabel_ = new QLabel(panel);
    statusLabel_->setStyleSheet(QStringLiteral(
        "background:#eff6ff; color:#1e40af; padding:6px 10px; border-radius:6px; font-weight:600;"));
    panelLayout->addWidget(statusLabel_);

    log_ = new QPlainTextEdit(panel);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(2000);
    log_->setMinimumHeight(130);
    panelLayout->addWidget(log_, 1);

    panel->setMinimumWidth(370);

    // ---------------- 右侧地图卡片（含图例栏） ----------------
    auto* mapCard = new QFrame(central);
    mapCard->setStyleSheet(QStringLiteral(
        "QFrame { background:#ffffff; border:1px solid #e2e8f0; border-radius:10px; }"));
    auto* mapCardLayout = new QVBoxLayout(mapCard);
    mapCardLayout->setContentsMargins(10, 8, 10, 10);
    mapCardLayout->setSpacing(6);

    auto* legendBar = new QHBoxLayout();
    auto* legendLabel = new QLabel(
        QStringLiteral("图例：  "
                       "<span style='color:#16a34a;font-weight:700;'>━━</span> 畅通   "
                       "<span style='color:#d97706;font-weight:700;'>━━</span> 缓行   "
                       "<span style='color:#dc2626;font-weight:700;'>━━</span> 拥堵   |   "
                       "<span style='color:#ee843c;font-weight:700;'>●</span> 景点   "
                       "<span style='color:#4682dc;font-weight:700;'>●</span> 教学楼   "
                       "<span style='color:#ebbd46;font-weight:700;'>●</span> 设施"),
        mapCard);
    legendLabel->setTextFormat(Qt::RichText);
    legendLabel->setStyleSheet(QStringLiteral("font-size:12px; color:#475569; border:none;"));
    legendBar->addWidget(legendLabel);
    legendBar->addStretch(1);
    mapCardLayout->addLayout(legendBar);

    map_ = new MapView(mapCard);
    map_->setStyleSheet(QStringLiteral("QGraphicsView { border:1px solid #e2e8f0; border-radius:8px; }"));
    map_->setService(&service_);
    mapCardLayout->addWidget(map_, 1);

    connect(fitBtn, &QPushButton::clicked, map_, &MapView::fitAll);

    // 左侧面板放入滚动区，避免小屏时内容被裁切
    auto* scroll = new QScrollArea(central);
    scroll->setWidgetResizable(true);
    scroll->setWidget(panel);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumWidth(390);
    scroll->setMaximumWidth(440);

    central->addWidget(scroll);
    central->addWidget(mapCard);
    central->setStretchFactor(0, 0);
    central->setStretchFactor(1, 1);
    wrapperLayout->addWidget(central, 1);
    setCentralWidget(wrapper);

    // ---------------- 信号 ----------------
    connect(siteCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MainWindow::onSiteChanged);
    connect(timeSlider_, &QSlider::valueChanged, this, &MainWindow::onTimeChanged);
    connect(map_, &MapView::nodeClicked, this, &MainWindow::onMapClicked);
    connect(singleBtn, &QPushButton::clicked, this, &MainWindow::planSingleRoute);
    connect(tripBtn, &QPushButton::clicked, this, &MainWindow::planRoundTrip);
    connect(cmpBtn, &QPushButton::clicked, this, &MainWindow::runAlgorithmCompare);
    connect(benchBtn, &QPushButton::clicked, this, &MainWindow::runBatchBenchmark);
    connect(clearBtn, &QPushButton::clicked, this, &MainWindow::clearSelection);
    connect(poiBtn, &QPushButton::clicked, this, &MainWindow::useSelectedPoiAsTarget);
    connect(poiList_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) { (void)item; useSelectedPoiAsTarget(); });

    onTimeChanged(timeSlider_->value());
    log(QStringLiteral("就绪：点击地图上的任意节点设置起点，或点击右上角「一键体验示例路线」。"));
}

double MainWindow::clockSeconds() const {
    return static_cast<double>(timeSlider_->value()) * 0.1 * 3600.0;
}

ts::Metric MainWindow::currentMetric() const {
    return static_cast<ts::Metric>(metricCombo_->currentData().toInt());
}

ts::TspAlgorithm MainWindow::currentTsp() const {
    return static_cast<ts::TspAlgorithm>(tspCombo_->currentData().toInt());
}

void MainWindow::onTimeChanged(int tenthHours) {
    const double hours = tenthHours * 0.1;
    const int hh = static_cast<int>(hours);
    const int mm = static_cast<int>((hours - hh) * 60);
    const double w = ts::DirectedGraph::peakWeight(hours * 3600.0);
    QString tag = QStringLiteral("平峰");
    if (w > 0.75) {
        tag = QStringLiteral("高峰（拥堵）");
    } else if (w > 0.3) {
        tag = QStringLiteral("次高峰");
    }
    timeLabel_->setText(QStringLiteral("时间：%1:%2  ·  %3")
                            .arg(hh, 2, 10, QLatin1Char('0'))
                            .arg(mm, 2, 10, QLatin1Char('0'))
                            .arg(tag));
    map_->updateCongestion(hours * 3600.0);
}

void MainWindow::onSiteChanged(int index) {
    if (!service_.selectSite(index)) return;
    map_->setService(&service_);
    map_->setStart(ts::kInvalidNode);
    ts::ArrayList<ts::NodeId> empty;
    map_->setTargets(empty);
    refreshPoiList();
    refreshStatus();
    onTimeChanged(timeSlider_->value());
    log(QStringLiteral("已加载：%1（%2）  节点 %3 · 有向边 %4 · POI %5")
            .arg(QString::fromStdString(service_.site().name))
            .arg(service_.site().kind == ts::SiteKind::Campus ? QStringLiteral("校园")
                                                             : QStringLiteral("景区"))
            .arg(service_.graph().nodeCount())
            .arg(service_.graph().arcCount())
            .arg(service_.pois().size()));
}

void MainWindow::refreshPoiList() {
    poiList_->clear();
    const auto& pois = service_.pois();
    for (int i = 0; i < pois.size(); ++i) {
        const QString text = QStringLiteral("%1  ·  %2  ·  ★%3")
                                 .arg(QString::fromStdString(pois[i].name))
                                 .arg(QString::fromStdString(pois[i].category))
                                 .arg(pois[i].rating, 0, 'f', 1);
        auto* item = new QListWidgetItem(text, poiList_);
        item->setData(Qt::UserRole, pois[i].nodeId);
    }
}

void MainWindow::refreshStatus() {
    statusLabel_->setText(QStringLiteral("数据规模：节点 %1 · 有向边 %2 · POI %3")
                              .arg(service_.graph().nodeCount())
                              .arg(service_.graph().arcCount())
                              .arg(service_.pois().size()));
}

void MainWindow::log(const QString& text) {
    log_->appendPlainText(text);
}

void MainWindow::onMapClicked(int nodeId) {
    if (map_->start() == ts::kInvalidNode) {
        map_->setStart(nodeId);
        log(QStringLiteral("起点：%1")
                .arg(QString::fromStdString(service_.graph().node(nodeId).name)));
        return;
    }
    ts::ArrayList<ts::NodeId> targets = map_->targets();
    if (targets.size() >= 12) {
        log(QStringLiteral("途经点已达上限 12 个。"));
        return;
    }
    targets.pushBack(nodeId);
    map_->setTargets(targets);
    log(QStringLiteral("途经点 %1：%2")
            .arg(targets.size())
            .arg(QString::fromStdString(service_.graph().node(nodeId).name)));
}

void MainWindow::useSelectedPoiAsTarget() {
    QListWidgetItem* item = poiList_->currentItem();
    if (item == nullptr) {
        log(QStringLiteral("请先在 POI 列表中选择一项。"));
        return;
    }
    onMapClicked(item->data(Qt::UserRole).toInt());
}

void MainWindow::clearSelection() {
    map_->setStart(ts::kInvalidNode);
    ts::ArrayList<ts::NodeId> empty;
    map_->setTargets(empty);
    map_->clearOverlay();
    log(QStringLiteral("已清空选点。"));
}

void MainWindow::planSingleRoute() {
    const ts::NodeId s = map_->start();
    const ts::ArrayList<ts::NodeId>& targets = map_->targets();
    if (s == ts::kInvalidNode || targets.empty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先在地图上选择起点和至少一个终点。"));
        return;
    }
    const ts::NodeId t = targets[targets.size() - 1];
    const ts::Metric metric = currentMetric();
    const bool useAstar = routerCombo_->currentData().toInt() == 1;
    const ts::RouteResult r =
        service_.planSingle(s, t, metric, service_.allowedModes(), clockSeconds(), useAstar);

    if (!r.found) {
        log(QStringLiteral("未找到可行路径（可能受通行方式限制或路网不连通）。"));
        return;
    }
    map_->showSinglePath(r.path);
    QString detail = QStringLiteral(
                         "单点导航 · %1 → %2\n"
                         "  优化目标：%3\n"
                         "  路网距离：%4   预计用时：%5\n"
                         "  目标函数值：%6   经停节点：%7\n"
                         "  算法：%8   出堆节点：%9   松弛次数：%10   耗时：%11 μs")
                         .arg(QString::fromStdString(service_.graph().node(s).name))
                         .arg(QString::fromStdString(service_.graph().node(t).name))
                         .arg(QString::fromUtf8(ts::metricName(metric)))
                         .arg(fmtKm(r.distance))
                         .arg(fmtTime(r.seconds))
                         .arg(r.cost, 0, 'f', 1)
                         .arg(r.path.size())
                         .arg(useAstar ? QStringLiteral("A*") : QStringLiteral("Dijkstra"))
                         .arg(r.settled)
                         .arg(r.relaxed)
                         .arg(r.micros, 0, 'f', 1);
    log(detail);
}

void MainWindow::planRoundTrip() {
    const ts::NodeId s = map_->start();
    const ts::ArrayList<ts::NodeId>& targets = map_->targets();
    if (s == ts::kInvalidNode || targets.empty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("多点回路需要起点和至少一个途经点。"));
        return;
    }
    const ts::Metric metric = currentMetric();
    const ts::TspAlgorithm algo = currentTsp();
    const ts::RoundTripPlan plan =
        service_.planRoundTrip(s, targets, algo, metric, clockSeconds());
    if (!plan.ok) {
        log(QStringLiteral("多点回路规划失败（图不连通或途经点不可达）。"));
        return;
    }
    map_->showRoundTripPath(plan.path);

    QString order;
    for (int i = 0; i < plan.waypoints.size(); ++i) {
        if (i > 0) order += QStringLiteral(" → ");
        order += QString::fromStdString(service_.graph().node(plan.waypoints[i]).name);
    }
    log(QStringLiteral(
            "多点回路 · %1\n"
            "  访问顺序：%2\n"
            "  目标函数值：%3   总距离：%4   总用时：%5\n"
            "  算法：%6   搜索结点/改进次数：%7   耗时：%8 μs   是否最优：%9")
            .arg(QString::fromUtf8(ts::metricName(metric)))
            .arg(order)
            .arg(plan.tsp.cost, 0, 'f', 1)
            .arg(fmtKm(plan.totalDistance))
            .arg(fmtTime(plan.totalSeconds))
            .arg(QString::fromUtf8(ts::tspAlgorithmName(algo)))
            .arg(plan.tsp.explored)
            .arg(plan.tsp.micros, 0, 'f', 1)
            .arg(plan.tsp.optimal ? QStringLiteral("是") : QStringLiteral("否（启发式）")));
}

void MainWindow::runAlgorithmCompare() {
    const ts::NodeId s = map_->start();
    const ts::ArrayList<ts::NodeId>& targets = map_->targets();
    if (s == ts::kInvalidNode || targets.empty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先选择起点与终点。"));
        return;
    }
    const ts::NodeId t = targets[targets.size() - 1];
    const ts::Metric metric = currentMetric();
    const auto cmp = service_.compareSingle(s, t, metric, service_.allowedModes(), clockSeconds());
    if (!cmp.dijkstra.found || !cmp.astar.found) {
        log(QStringLiteral("对比失败：路径不可达。"));
        return;
    }
    log(QStringLiteral(
            "Dijkstra vs A*（目标：%1）\n"
            "  Dijkstra：cost=%2  出堆=%3  耗时=%4 μs\n"
            "  A*      ：cost=%5  出堆=%6  耗时=%7 μs\n"
            "  一致性：%8   扩展节点减少：%9%%")
            .arg(QString::fromUtf8(ts::metricName(metric)))
            .arg(cmp.dijkstra.cost, 0, 'f', 1)
            .arg(cmp.dijkstra.settled)
            .arg(cmp.dijkstra.micros, 0, 'f', 1)
            .arg(cmp.astar.cost, 0, 'f', 1)
            .arg(cmp.astar.settled)
            .arg(cmp.astar.micros, 0, 'f', 1)
            .arg(std::fabs(cmp.dijkstra.cost - cmp.astar.cost) < 1e-6 ? QStringLiteral("等价")
                                                                      : QStringLiteral("不一致"))
            .arg(cmp.dijkstra.settled > 0
                     ? (1.0 - static_cast<double>(cmp.astar.settled) / cmp.dijkstra.settled) * 100.0
                     : 0.0,
                 0, 'f', 1));
}

void MainWindow::runDemo() {
    const auto& pois = service_.pois();
    int sIdx = -1;
    int tIdx = -1;
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].kind == ts::NodeKind::Attraction) {
            if (sIdx < 0) {
                sIdx = i;
            } else if (tIdx < 0) {
                tIdx = i;
                break;
            }
        }
    }
    if (sIdx < 0) return;
    map_->setStart(pois[sIdx].nodeId);
    ts::ArrayList<ts::NodeId> targets;
    if (tIdx >= 0) targets.pushBack(pois[tIdx].nodeId);
    map_->setTargets(targets);
    planSingleRoute();
    planRoundTrip();
}

void MainWindow::runBatchBenchmark() {
    const ts::DirectedGraph& g = service_.graph();
    if (g.nodeCount() < 10) return;
    ts::ShortestPathSolver solver(&g);
    std::mt19937 rng(2026u + static_cast<unsigned>(service_.siteIndex()));
    const int samples = 200;
    double td = 0.0;
    double ta = 0.0;
    long long settledD = 0;
    long long settledA = 0;
    int valid = 0;
    for (int i = 0; i < samples; ++i) {
        const int a = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        const int b = static_cast<int>(rng() % static_cast<unsigned>(g.nodeCount()));
        if (a == b) continue;
        auto t0 = std::chrono::steady_clock::now();
        const ts::RouteResult rd =
            solver.dijkstra(a, b, ts::Metric::Distance, service_.allowedModes(), clockSeconds(), true);
        td += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - t0)
                                      .count()) / 1000.0;
        t0 = std::chrono::steady_clock::now();
        const ts::RouteResult ra =
            solver.astar(a, b, ts::Metric::Distance, service_.allowedModes(), clockSeconds());
        ta += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - t0)
                                      .count()) / 1000.0;
        settledD += rd.settled;
        settledA += ra.settled;
        ++valid;
    }
    if (valid == 0) return;
    const double avgD = td / valid;
    const double avgA = ta / valid;
    log(QStringLiteral(
            "批量基准（%1 次随机单点查询，最短距离）\n"
            "  Dijkstra：平均 %2 μs，平均出堆 %3 个节点\n"
            "  A*      ：平均 %4 μs，平均出堆 %5 个节点\n"
            "  加速比：%6x")
            .arg(valid)
            .arg(avgD, 0, 'f', 2)
            .arg(settledD / valid)
            .arg(avgA, 0, 'f', 2)
            .arg(settledA / valid)
            .arg(avgA > 0 ? avgD / avgA : 0.0, 0, 'f', 2));

    // 可选：导出 CSV，供报告画图
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出基准数据"), QStringLiteral("route_compare.csv"),
        QStringLiteral("CSV (*.csv)"));
    if (!path.isEmpty()) {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&f);
            out.setEncoding(QStringConverter::Utf8);
            out << "site,algorithm,samples,avg_us,avg_settled\n";
            out << QString::fromStdString(service_.site().name) << ",dijkstra," << valid << ","
                << avgD << "," << settledD / valid << "\n";
            out << QString::fromStdString(service_.site().name) << ",astar," << valid << ","
                << avgA << "," << settledA / valid << "\n";
            log(QStringLiteral("已导出：%1").arg(path));
        }
    }
}
