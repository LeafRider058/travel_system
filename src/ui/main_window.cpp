// src/ui/main_window.cpp
#include "main_window.h"

#include "map_quality.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTextStream>
#include <QTime>
#include <QToolButton>
#include <QVBoxLayout>
#include <chrono>
#include <cmath>
#include <random>

#include "app_theme.h"
#include "map_road_extractor.h"
#include "map_tiles.h"
#include "map_view.h"
#include "motion.h"

namespace {

// 把算法名翻译成用户看得懂的大白话（只影响界面文案，不影响算法本身）
QString routerFriendlyName(ts::RouterMode mode) {
    switch (mode) {
        case ts::RouterMode::AStarLandmark:
            return QStringLiteral("A* 地标加速（先算好几个「地标」到各处的距离，估得更准）");
        case ts::RouterMode::AStar:
            return QStringLiteral("A*（朝目标方向优先搜索）");
        case ts::RouterMode::Dijkstra:
            break;
    }
    return QStringLiteral("Dijkstra（从起点一圈圈向外搜索）");
}

QString tspShortName(ts::TspAlgorithm algo) {
    switch (algo) {
        case ts::TspAlgorithm::BranchAndBound:
            return QStringLiteral("分支限界");
        case ts::TspAlgorithm::HeldKarp:
            return QStringLiteral("状压 DP");
        case ts::TspAlgorithm::NearestNeighbor2Opt:
            return QStringLiteral("2-opt 近似");
    }
    return QStringLiteral("未知");
}

QString tspFriendlyName(ts::TspAlgorithm algo) {
    switch (algo) {
        case ts::TspAlgorithm::BranchAndBound:
            return QStringLiteral("分支限界（把所有走法列出来，遇到明显更差的就提前放弃）");
        case ts::TspAlgorithm::HeldKarp:
            return QStringLiteral("状态压缩 DP（记住走过的点组合，避免重复计算）");
        case ts::TspAlgorithm::NearestNeighbor2Opt:
            return QStringLiteral("最近邻 + 2-opt（先去最近的点，再反复调换顺序优化）");
    }
    return QStringLiteral("未知算法");
}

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
    // service_ 在成员构造时已经 selectSite(0) 建好路网，这里不再重复调用——
    // 同一个站点建两次图纯属浪费（将来 buildSite 变重时就是真问题）。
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

    // ---------------- 左侧高德风格路线规划抽屉 ----------------
    auto* panel = new QWidget(central);
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(2, 2, 8, 2);
    panelLayout->setSpacing(10);

    // 1. 顶部高德风格「选景区 + 起终点」卡片
    auto* routeCard = new QFrame(panel);
    routeCard->setObjectName(QStringLiteral("RouteSearchCard"));
    routeCard->setStyleSheet(QStringLiteral(
        "QFrame#RouteSearchCard { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }"));
    travel::ui::applyCardShadow(routeCard, 14, 3, 14);
    auto* rcLayout = new QVBoxLayout(routeCard);
    rcLayout->setContentsMargins(14, 12, 14, 12);
    rcLayout->setSpacing(8);

    // 园区按地区分类：220 个内置园区平铺一格很难找，先选城市再选园区
    auto* regionRow = new QHBoxLayout();
    auto* regionIcon = new QLabel(QStringLiteral("当前地区"), routeCard);
    regionIcon->setStyleSheet(QStringLiteral(
        "background:#f1f5f9; color:#475569; padding:3px 8px; border-radius:6px; font-weight:700; font-size:12px;"));
    siteRegionCombo_ = new QComboBox(routeCard);
    siteRegionCombo_->setToolTip(QStringLiteral("按城市收窄园区列表；括号内是该城市的园区数量"));
    rebuildSiteRegionCombo();
    regionRow->addWidget(regionIcon);
    regionRow->addWidget(siteRegionCombo_, 1);
    rcLayout->addLayout(regionRow);

    auto* siteRow = new QHBoxLayout();
    auto* siteIcon = new QLabel(QStringLiteral("当前园区"), routeCard);
    siteIcon->setStyleSheet(QStringLiteral(
        "background:#eff6ff; color:#1d4ed8; padding:3px 8px; border-radius:6px; font-weight:700; font-size:12px;"));
    siteCombo_ = new QComboBox(routeCard);
    siteCombo_->setToolTip(QStringLiteral("园区（景区 / 校园）；编号按当前地区内的顺序重新排列"));
    rebuildSiteCombo(-1);
    siteRow->addWidget(siteIcon);
    siteRow->addWidget(siteCombo_, 1);
    rcLayout->addLayout(siteRow);

    // 起终点：既可输入地点名（模糊匹配），也可点右侧「选点」去地图上拾取
    auto* pinBox = new QFrame(routeCard);
    pinBox->setObjectName(QStringLiteral("PinBox"));
    pinBox->setStyleSheet(QStringLiteral(
        "QFrame#PinBox { background:#f8fafc; border:1px solid #e2e8f0; border-radius:8px; }"));
    auto* pinLayout = new QVBoxLayout(pinBox);
    pinLayout->setContentsMargins(10, 8, 10, 8);
    pinLayout->setSpacing(6);

    auto makePinCombo = [pinBox](const QString& placeholder) {
        auto* c = new QComboBox(pinBox);
        c->setEditable(true);
        c->setInsertPolicy(QComboBox::NoInsert);
        c->setMinimumHeight(30);
        c->lineEdit()->setPlaceholderText(placeholder);
        c->lineEdit()->setClearButtonEnabled(true);
        if (c->completer() != nullptr) {
            c->completer()->setFilterMode(Qt::MatchContains);
            c->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        }
        return c;
    };

    auto* oRow = new QHBoxLayout();
    auto* oDot = new QLabel(QStringLiteral("起"), pinBox);
    oDot->setFixedSize(20, 20);
    oDot->setAlignment(Qt::AlignCenter);
    oDot->setStyleSheet(QStringLiteral(
        "background:#10b981; color:#ffffff; border-radius:10px; font-size:11px; font-weight:800;"));
    originCombo_ = makePinCombo(QStringLiteral("点地图选点，或输入地点名"));
    originCombo_->setToolTip(QStringLiteral("支持输入地点名模糊搜索，例如「图书馆」「东门」"));
    originPickBtn_ = new QPushButton(QStringLiteral("选点"), pinBox);
    originPickBtn_->setProperty("role", QStringLiteral("secondary"));
    originPickBtn_->setFixedHeight(30);
    originPickBtn_->setFixedWidth(52);
    originPickBtn_->setStyleSheet(QStringLiteral("QPushButton { padding:1px 5px; font-size:12px; }"));
    originPickBtn_->setCursor(Qt::PointingHandCursor);
    originPickBtn_->setToolTip(QStringLiteral("进入拾取模式，在地图上点一下指定起点"));
    oRow->addWidget(oDot);
    oRow->addWidget(originCombo_, 1);
    oRow->addWidget(originPickBtn_);
    pinLayout->addLayout(oRow);

    auto* dRow = new QHBoxLayout();
    auto* dDot = new QLabel(QStringLiteral("终"), pinBox);
    dDot->setFixedSize(20, 20);
    dDot->setAlignment(Qt::AlignCenter);
    dDot->setStyleSheet(QStringLiteral(
        "background:#ef4444; color:#ffffff; border-radius:10px; font-size:11px; font-weight:800;"));
    destCombo_ = makePinCombo(QStringLiteral("点地图选点，或输入地点名"));
    destCombo_->setToolTip(QStringLiteral("输入地点名后回车即可设为终点；已选终点时会被替换"));
    destPickBtn_ = new QPushButton(QStringLiteral("选点"), pinBox);
    destPickBtn_->setProperty("role", QStringLiteral("secondary"));
    destPickBtn_->setFixedHeight(30);
    destPickBtn_->setFixedWidth(52);
    destPickBtn_->setStyleSheet(QStringLiteral("QPushButton { padding:1px 5px; font-size:12px; }"));
    destPickBtn_->setCursor(Qt::PointingHandCursor);
    destPickBtn_->setToolTip(QStringLiteral("进入拾取模式，在地图上点一下指定终点"));
    dRow->addWidget(dDot);
    dRow->addWidget(destCombo_, 1);
    dRow->addWidget(destPickBtn_);
    pinLayout->addLayout(dRow);

    pickBanner_ = new QLabel(pinBox);
    pickBanner_->setWordWrap(true);
    pickBanner_->setStyleSheet(QStringLiteral(
        "background:#eff6ff; color:#1d4ed8; border:1px dashed #93c5fd;"
        "border-radius:6px; padding:5px 8px; font-size:12px; font-weight:700;"));
    pickBanner_->setVisible(false);
    pinLayout->addWidget(pickBanner_);
    rcLayout->addWidget(pinBox);

    // 主操作按钮不放在这里：参数（时间/偏好）先于按钮，避免「点完才发现还能调」
    panelLayout->addWidget(routeCard);

    // 2. 高德风格 ETA 行程预计卡片
    auto* etaCard = new QFrame(panel);
    etaCard->setObjectName(QStringLiteral("EtaCard"));
    etaCard->setStyleSheet(QStringLiteral(
        "QFrame#EtaCard { background: qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #eff6ff, stop:1 #f0fdf4);"
        "border: 1px solid #bfdbfe; border-radius: 12px; }"));
    auto* etaLayout = new QVBoxLayout(etaCard);
    etaLayout->setContentsMargins(14, 12, 14, 12);
    etaLayout->setSpacing(4);

    etaTitleLabel_ = new QLabel(QStringLiteral("尚未规划路线"), etaCard);
    etaTitleLabel_->setStyleSheet(QStringLiteral("font-size:12px; font-weight:700; color:#1d4ed8;"));
    etaLayout->addWidget(etaTitleLabel_);

    auto* kpiRow = new QHBoxLayout();
    etaTimeLabel_ = new QLabel(QStringLiteral("-- 分钟"), etaCard);
    etaTimeLabel_->setStyleSheet(QStringLiteral("font-size:22px; font-weight:800; color:#0f172a;"));
    etaDistLabel_ = new QLabel(QStringLiteral("-- 米"), etaCard);
    etaDistLabel_->setStyleSheet(QStringLiteral(
        "font-size:14px; font-weight:700; color:#047857; background:#d1fae5;"
        "padding:3px 10px; border-radius:10px;"));
    kpiRow->addWidget(etaTimeLabel_);
    kpiRow->addSpacing(8);
    kpiRow->addWidget(etaDistLabel_);
    kpiRow->addStretch(1);
    etaLayout->addLayout(kpiRow);

    etaMetaLabel_ = new QLabel(QStringLiteral("支持最短距离、实时拥挤度最快及混合交通分层寻路"), etaCard);
    etaMetaLabel_->setStyleSheet(QStringLiteral("font-size:12px; color:#475569;"));
    etaMetaLabel_->setWordWrap(true);
    etaLayout->addWidget(etaMetaLabel_);

    etaSeqLabel_ = new QLabel(QStringLiteral("提示：点击地图选点，或点右上角「一键体验示例路线」"), etaCard);
    etaSeqLabel_->setStyleSheet(QStringLiteral("font-size:12px; color:#334155;"));
    etaSeqLabel_->setWordWrap(true);
    etaLayout->addWidget(etaSeqLabel_);

    // 分步路段：默认收起，需要时点开看「先到哪、再走多远」
    stepsToggle_ = new QToolButton(etaCard);
    stepsToggle_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    stepsToggle_->setCheckable(true);
    stepsToggle_->setChecked(false);
    stepsToggle_->setCursor(Qt::PointingHandCursor);
    stepsToggle_->setStyleSheet(QStringLiteral(
        "QToolButton { background:transparent; border:none; color:#1d4ed8;"
        "font-size:12px; font-weight:700; padding:2px 0; text-align:left; }"
        "QToolButton:hover { color:#1e40af; }"));
    stepsToggle_->setVisible(false);
    etaLayout->addWidget(stepsToggle_);

    stepsList_ = new QListWidget(etaCard);
    stepsList_->setVisible(false);
    stepsList_->setWordWrap(true);
    stepsList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    stepsList_->setMaximumHeight(196);
    stepsList_->setStyleSheet(QStringLiteral(
        "QListWidget { background:#ffffff; border:1px solid #e2e8f0; border-radius:8px; font-size:12px; }"
        "QListWidget::item { padding:4px 8px; }"));
    etaLayout->addWidget(stepsList_);
    connect(stepsToggle_, &QToolButton::toggled, this, &MainWindow::setStepsExpanded);


    // 3. 出行策略与实时路况时间轴
    auto* condBox = new QGroupBox(QStringLiteral("出行策略与实时路况"), panel);
    auto* condLayout = new QVBoxLayout(condBox);
    timeLabel_ = new QLabel(condBox);
    timeLabel_->setStyleSheet(QStringLiteral("font-weight:700; color:#1e3a8a;"));
    timeSlider_ = new QSlider(Qt::Horizontal, condBox);
    timeSlider_->setRange(0, 239);  // 0.0h ~ 23.9h
    timeSlider_->setValue(80);      // 08:00
    condLayout->addWidget(timeLabel_);

    // 快捷时段：不用拿鼠标去拖滑块找 08:00
    auto* presetRow = new QHBoxLayout();
    presetRow->setSpacing(6);
    struct TimePreset {
        QString label;
        double hours;  // <0 表示「当前时刻」
        QString tip;
    };
    const QList<TimePreset> presets = {
        {QStringLiteral("现在"), -1.0, QStringLiteral("跳到当前时刻")},
        {QStringLiteral("早高峰"), 8.0, QStringLiteral("08:00 通勤与入园早高峰，出入口干线易拥堵")},
        {QStringLiteral("午间"), 12.5, QStringLiteral("12:30 核心景点/食堂区域繁忙，外围干线通畅")},
        {QStringLiteral("晚高峰"), 18.0, QStringLiteral("18:00 返程与下班晚高峰，主干出口易缓行拥堵")},
    };
    for (const TimePreset& p : presets) {
        auto* chip = new QPushButton(p.label, condBox);
        chip->setProperty("role", QStringLiteral("secondary"));
        chip->setCursor(Qt::PointingHandCursor);
        chip->setFixedHeight(24);
        chip->setToolTip(p.tip);
        chip->setStyleSheet(QStringLiteral("QPushButton { padding:2px 10px; font-size:12px; border-radius:12px; }"));
        const double h = p.hours;
        connect(chip, &QPushButton::clicked, this, [this, h]() {
            double hours = h;
            if (hours < 0.0) {
                const QTime now = QTime::currentTime();
                hours = static_cast<double>(now.hour()) + now.minute() / 60.0;
            }
            timeSlider_->setValue(static_cast<int>(hours * 10.0 + 0.5));
        });
        presetRow->addWidget(chip);
    }
    presetRow->addStretch(1);
    condLayout->addLayout(presetRow);
    condLayout->addWidget(timeSlider_);

    auto* metricRow = new QHBoxLayout();
    metricRow->addWidget(new QLabel(QStringLiteral("偏好策略："), condBox));
    metricCombo_ = new QComboBox(condBox);
    metricCombo_->addItem(QStringLiteral("最短距离（步行）"),
                          static_cast<int>(ts::Metric::Distance));
    metricCombo_->addItem(QStringLiteral("实时最快（步行·避拥堵）"),
                          static_cast<int>(ts::Metric::Time));
    metricCombo_->addItem(QStringLiteral("混合交通最快（步行+电瓶车）"),
                          static_cast<int>(ts::Metric::MultimodalTime));
    metricCombo_->setToolTip(QStringLiteral(
        "最短距离：纯步行，按实际路网最短距离选路\n"
        "实时最快：纯步行，结合当前道路拥堵度自动绕行拥堵路段\n"
        "混合交通最快：分层图求解，智能组合步行与电瓶车/自行车（含候车取车换乘代价）"));
    metricRow->addWidget(metricCombo_, 1);
    condLayout->addLayout(metricRow);
    updateMetricComboLabels();

    // 换乘耗时口径开关：课程 PPT 默认「随地有车 / 上车即走」（0s），也支持计入现实取车/候车等待（45s）
    instantBoardCheck_ = new QCheckBox(
        QStringLiteral("上车即走 / 随地有车（换乘 0s，不勾计 45s 候车）"), condBox);
    instantBoardCheck_->setChecked(false);
    instantBoardCheck_->setToolTip(QStringLiteral(
        "勾选：严格按课程假设「校园随处有自行车 / 景区电瓶车上车即走」，换乘惩罚 0 秒；\n"
        "取消勾选：模拟现实取还车 / 候车等待（上车 45s，下车 ≤12s）。"));
    instantBoardCheck_->setStyleSheet(QStringLiteral(
        "QCheckBox { font-size:11.5px; color:#475569; background:transparent; }"));
    connect(instantBoardCheck_, &QCheckBox::toggled, this, [this](bool instant) {
        ts::TransportProfile prof = service_.profile();
        prof.modeSwitchPenalty = instant ? 0.0 : 45.0;
        service_.setProfile(prof);
        if (lastPlanKind_ == LastPlanKind::Single && map_->start() != ts::kInvalidNode &&
            !map_->targets().empty()) {
            planSingleRouteInternal(true);
        } else if (lastPlanKind_ == LastPlanKind::RoundTrip && map_->start() != ts::kInvalidNode &&
                   !map_->targets().empty()) {
            planRoundTripInternal(true);
        }
    });
    condLayout->addWidget(instantBoardCheck_);

    // 算法与性能测试：默认收起，不打扰只想找条路的人
    auto* advToggle = new QToolButton(condBox);
    advToggle->setToolButtonStyle(Qt::ToolButtonTextOnly);
    advToggle->setCheckable(true);
    advToggle->setChecked(false);
    advToggle->setCursor(Qt::PointingHandCursor);
    advToggle->setText(QStringLiteral("▸ 算法与性能测试（默认不用动）"));
    advToggle->setToolTip(QStringLiteral("课程演示用：切换找路/排顺序算法，或跑算法对比与批量测速。"));
    advToggle->setStyleSheet(QStringLiteral(
        "QToolButton { background:transparent; border:none; color:#475569;"
        "font-size:12px; font-weight:700; padding:2px 0; text-align:left; }"
        "QToolButton:hover { color:#1d4ed8; }"));

    auto* advBody = new QWidget(condBox);
    auto* advLayout = new QVBoxLayout(advBody);
    advLayout->setContentsMargins(0, 4, 0, 0);
    advLayout->setSpacing(6);

    auto* algoRow = new QHBoxLayout();

    // 找路算法：下拉框只放短语，完整解释放在鼠标悬停提示里
    routerCombo_ = new QComboBox(condBox);
    routerCombo_->addItem(QStringLiteral("Dijkstra 全向搜索"), 0);
    routerCombo_->setItemData(
        0,
        QStringLiteral("从起点一圈一圈向外扩散，发现更短的路就更新。\n"
                       "一定能找到最短路径，但会把很多跟终点无关的路口也查一遍。"),
        Qt::ToolTipRole);
    routerCombo_->addItem(QStringLiteral("A* 朝目标搜索"), 1);
    routerCombo_->setItemData(
        1,
        QStringLiteral("在 Dijkstra 基础上，先估一下每个路口离终点还有多远，\n"
                       "优先往终点方向找。路径一样是最短的，但查的路口更少、更快。"),
        Qt::ToolTipRole);
    routerCombo_->addItem(QStringLiteral("A* 地标加速"), 2);
    routerCombo_->setItemData(
        2,
        QStringLiteral("先预存 8 个「地标」路口到全图各处的距离，用三角不等式估出\n"
                       "当前位置离终点至少还有多远。估得比直线距离准得多，\n"
                       "所以查的路口更少。结果同样是最短路径，绝不走远路。"),
        Qt::ToolTipRole);
    routerCombo_->setToolTip(QStringLiteral(
        "选一种找路的方法。\n"
        "三种都能找到最短路径，区别只在「查了多少路口」。\n"
        "Dijkstra 全查；A* 朝终点方向查；A* 地标加速估得最准、查得最少。"));

    tspCombo_ = new QComboBox(condBox);
    tspCombo_->addItem(QStringLiteral("分支限界 精确"),
                       static_cast<int>(ts::TspAlgorithm::BranchAndBound));
    tspCombo_->setItemData(
        0,
        QStringLiteral("把所有可能的游览顺序一个个试，发现当前这条已经比已知最好方案更差，\n"
                       "就不再往下试了。路程最短有保证，但途经点一多会明显变慢。"),
        Qt::ToolTipRole);
    tspCombo_->addItem(QStringLiteral("状压 DP 精确"),
                       static_cast<int>(ts::TspAlgorithm::HeldKarp));
    tspCombo_->setItemData(
        1,
        QStringLiteral("把「已经去过哪些点」压缩成一个二进制数记下来，\n"
                       "同一批点走过就不再重复算。保证最短，比逐个枚举快，点数多了吃内存。"),
        Qt::ToolTipRole);
    tspCombo_->addItem(QStringLiteral("2-opt 近似"),
                       static_cast<int>(ts::TspAlgorithm::NearestNeighbor2Opt));
    tspCombo_->setItemData(
        2,
        QStringLiteral("先按「每次去最近的点」串成一条路线，再反复交换两段顺序，\n"
                       "能变短就换。速度极快，适合点很多的情况，但不保证一定最短。"),
        Qt::ToolTipRole);
    tspCombo_->setToolTip(QStringLiteral(
        "选一种排游览顺序的方法。\n"
        "前两种保证最短；2-opt 不保证，但快几个数量级。"));

    algoRow->addWidget(routerCombo_, 1);
    algoRow->addWidget(tspCombo_, 1);
    advLayout->addLayout(algoRow);

    auto* cmpBtns = new QHBoxLayout();
    auto* cmpBtn = new QPushButton(QStringLiteral("三种算法比一比"), condBox);
    cmpBtn->setToolTip(QStringLiteral(
        "用同一组起终点各跑一遍 Dijkstra / A* / A* 地标加速，\n"
        "看谁查的路口少、谁更快，以及三条路是否一样长。"));
    cmpBtn->setProperty("role", QStringLiteral("secondary"));
    auto* benchBtn = new QPushButton(QStringLiteral("随机测 200 次"), condBox);
    benchBtn->setToolTip(QStringLiteral("随机抽 200 组起终点连续测速，结果更稳，可导出 CSV。"));
    benchBtn->setProperty("role", QStringLiteral("secondary"));
    cmpBtns->addWidget(cmpBtn);
    cmpBtns->addWidget(benchBtn);
    advLayout->addLayout(cmpBtns);
    advBody->setVisible(false);
    condLayout->addWidget(advToggle);
    condLayout->addWidget(advBody);
    connect(advToggle, &QToolButton::toggled, this, [advToggle, advBody](bool on) {
        travel::ui::motion::setExpanded(advBody, on);
        advToggle->setText(on ? QStringLiteral("▾ 算法与性能测试（默认不用动）")
                              : QStringLiteral("▸ 算法与性能测试（默认不用动）"));
    });
    panelLayout->addWidget(condBox);

    // 主操作按钮：位于参数之后、结果之前，改完参数顺手就能点
    auto* planBtns = new QHBoxLayout();
    auto* singleBtn = new QPushButton(QStringLiteral("开始单点导航"), panel);
    singleBtn->setMinimumHeight(38);
    auto* tripBtn = new QPushButton(QStringLiteral("多点回路游览"), panel);
    tripBtn->setProperty("role", QStringLiteral("purple"));
    tripBtn->setMinimumHeight(38);
    planBtns->addWidget(singleBtn, 1);
    planBtns->addWidget(tripBtn, 1);
    panelLayout->addLayout(planBtns);

    auto* editRow = new QHBoxLayout();
    editRow->setSpacing(6);
    undoBtn_ = new QPushButton(QStringLiteral("撤销上一步"), panel);
    undoBtn_->setProperty("role", QStringLiteral("secondary"));
    undoBtn_->setFixedHeight(26);
    undoBtn_->setEnabled(false);
    undoBtn_->setToolTip(QStringLiteral("回退上一次选点（Ctrl+Z）"));
    undoBtn_->setStyleSheet(QStringLiteral("QPushButton { font-size:12px; padding:1px 10px; }"));
    auto* clearBtn = new QPushButton(QStringLiteral("清空选点"), panel);
    clearBtn->setProperty("role", QStringLiteral("secondary"));
    clearBtn->setFixedHeight(26);
    clearBtn->setToolTip(QStringLiteral("清空起点与全部途经点"));
    clearBtn->setStyleSheet(QStringLiteral("QPushButton { font-size:12px; padding:1px 10px; }"));
    editRow->addStretch(1);
    editRow->addWidget(undoBtn_);
    editRow->addWidget(clearBtn);
    panelLayout->addLayout(editRow);

    // 结果卡紧跟按钮下方，点完就能看到
    panelLayout->addWidget(etaCard);

    // 空状态：三张热门路线，点一下直接出结果
    quickBox_ = new QWidget(panel);
    auto* quickOuter = new QVBoxLayout(quickBox_);
    quickOuter->setContentsMargins(0, 0, 0, 0);
    quickOuter->setSpacing(6);
    auto* quickTitle = new QLabel(QStringLiteral("热门路线 · 点一下直接出发"), quickBox_);
    quickTitle->setStyleSheet(
        QStringLiteral("color:#0f172a; font-size:12px; font-weight:800; padding-left:2px;"));
    quickOuter->addWidget(quickTitle);
    quickLayout_ = new QVBoxLayout();
    quickLayout_->setContentsMargins(0, 0, 0, 0);
    quickLayout_->setSpacing(6);
    quickOuter->addLayout(quickLayout_);
    panelLayout->addWidget(quickBox_);

    // 4. 园区热门地点快捷列表
    auto* pickBox = new QGroupBox(QStringLiteral("园区热门地点（选中后加入路线）"), panel);
    auto* pickLayout = new QVBoxLayout(pickBox);
    auto* pickTop = new QHBoxLayout();
    labelCheck_ = new travel::ui::motion::ToggleSwitch(QStringLiteral("显示设施标签"), pickBox);
    labelCheck_->setChecked(false);
    auto* poiBtn = new QPushButton(QStringLiteral("+ 加入路线"), pickBox);
    poiBtn->setProperty("role", QStringLiteral("secondary"));
    poiBtn->setToolTip(QStringLiteral("第一个加入的地点作为起点，其余作为终点/途经点"));
    pickTop->addWidget(labelCheck_);
    pickTop->addStretch(1);
    pickTop->addWidget(poiBtn);
    pickLayout->addLayout(pickTop);
    connect(labelCheck_, &QCheckBox::toggled, this,
            [this](bool on) { map_->setFacilityLabelsVisible(on); });

    poiList_ = new QListWidget(pickBox);
    poiList_->setMaximumHeight(125);
    pickLayout->addWidget(poiList_);
    panelLayout->addWidget(pickBox);

    statusLabel_ = new QLabel(panel);
    statusLabel_->setStyleSheet(QStringLiteral(
        "background:#f8fafc; color:#475569; padding:5px 10px; border:1px solid #e2e8f0; border-radius:6px; font-size:12px;"));
    panelLayout->addWidget(statusLabel_);

    log_ = new QPlainTextEdit(panel);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(2000);
    log_->setMinimumHeight(96);
    log_->setMaximumHeight(130);
    panelLayout->addWidget(log_);

    panel->setMinimumWidth(375);

    // ---------------- 右侧高德风格地图画布卡片 ----------------
    auto* mapCard = new QFrame(central);
    mapCard->setObjectName(QStringLiteral("MapCard"));
    mapCard->setStyleSheet(QStringLiteral(
        "QFrame#MapCard { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }"));
    auto* mapCardLayout = new QVBoxLayout(mapCard);
    mapCardLayout->setContentsMargins(10, 8, 10, 10);
    mapCardLayout->setSpacing(8);

    auto* legendBar = new QHBoxLayout();
    legendBar->setSpacing(6);

    // 真实地图图层切换（高德平面图 / 高德真实卫星图 / 纯路网）
    layer2dBtn_ = new QPushButton(QStringLiteral("高德平面图"), mapCard);
    layerSatBtn_ = new QPushButton(QStringLiteral("高德卫星图"), mapCard);
    layerVecBtn_ = new QPushButton(QStringLiteral("纯路网"), mapCard);
    for (QPushButton* b : {layer2dBtn_, layerSatBtn_, layerVecBtn_}) {
        b->setCursor(Qt::PointingHandCursor);
        b->setFixedHeight(28);
    }
    legendBar->addWidget(layer2dBtn_);
    legendBar->addWidget(layerSatBtn_);
    legendBar->addWidget(layerVecBtn_);

    roadOverlayCheck_ = new travel::ui::motion::ToggleSwitch(QStringLiteral("叠加路网"), mapCard);
    roadOverlayCheck_->setChecked(true);
    legendBar->addWidget(roadOverlayCheck_);

    tileStatusLabel_ = new QLabel(QStringLiteral("正在加载高德地图..."), mapCard);
    tileStatusLabel_->setStyleSheet(QStringLiteral("font-size:11px; color:#64748b; margin-left:4px;"));
    legendBar->addWidget(tileStatusLabel_);
    legendBar->addStretch(1);

    auto* zoomInBtn = new QPushButton(QStringLiteral("＋ 放大"), mapCard);
    zoomInBtn->setProperty("role", QStringLiteral("secondary"));
    zoomInBtn->setFixedHeight(28);
    auto* zoomOutBtn = new QPushButton(QStringLiteral("－ 缩小"), mapCard);
    zoomOutBtn->setProperty("role", QStringLiteral("secondary"));
    zoomOutBtn->setFixedHeight(28);
    legendBar->addWidget(zoomInBtn);
    legendBar->addWidget(zoomOutBtn);
    mapCardLayout->addLayout(legendBar);

    auto* legendLabel = new QLabel(
        QStringLiteral("路况："
                       "<span style='color:#22c55e;font-weight:800;'>━━</span> 畅通  "
                       "<span style='color:#f59e0b;font-weight:800;'>━━</span> 缓行  "
                       "<span style='color:#ef4444;font-weight:800;'>━━</span> 拥堵  "
                       "<span style='color:#b91c1c;font-weight:800;'>━━</span> 严重  |  "
                       "混合路线："
                       "<span style='color:#059669;font-weight:800;'>╌╌</span> 步行  "
                       "<span style='color:#0284c7;font-weight:800;'>━━</span> 骑行  "
                       "<span style='color:#7c3aed;font-weight:800;'>━━</span> 电瓶车  "
                       "<span style='color:#7c3aed;font-weight:800;'>◎</span> 换乘  |  "
                       "<span style='color:#f97316;font-weight:800;'>●</span> 景点  "
                       "<span style='color:#0891b2;font-weight:800;'>◉</span> 设施（点击看详情）"),
        mapCard);
    legendLabel->setTextFormat(Qt::RichText);
    legendLabel->setStyleSheet(QStringLiteral("font-size:11px; color:#475569;"));
    mapCardLayout->addWidget(legendLabel);

    map_ = new MapView(mapCard);
    map_->setStyleSheet(QStringLiteral("QGraphicsView { border:1px solid #e2e8f0; border-radius:8px; }"));
    map_->setService(&service_);
    mapCardLayout->addWidget(map_, 1);

    connect(fitBtn, &QPushButton::clicked, map_, &MapView::fitAll);
    connect(zoomInBtn, &QPushButton::clicked, map_, &MapView::zoomIn);
    connect(zoomOutBtn, &QPushButton::clicked, map_, &MapView::zoomOut);
    connect(layer2dBtn_, &QPushButton::clicked, this, [this]() { setMapLayer(0); });
    connect(layerSatBtn_, &QPushButton::clicked, this, [this]() { setMapLayer(1); });
    connect(layerVecBtn_, &QPushButton::clicked, this, [this]() { setMapLayer(2); });
    connect(roadOverlayCheck_, &QCheckBox::toggled, map_, &MapView::setRoadOverlayVisible);
    connect(map_, &MapView::tileStatusChanged, tileStatusLabel_, &QLabel::setText);
    connect(map_, &MapView::roadLayerStitched, this, &MainWindow::onRoadLayerStitched);
    setMapLayer(0);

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
    connect(siteRegionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) {
                // 换城市：当前园区不在新地区就落到该地区第一个；仍在新地区则保持
                rebuildSiteCombo(service_.siteIndex());
                activateSiteFromCombo();
            });
    connect(siteCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MainWindow::onSiteChanged);
    connect(timeSlider_, &QSlider::valueChanged, this, &MainWindow::onTimeChanged);
    connect(metricCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (lastPlanKind_ == LastPlanKind::Single && map_ != nullptr &&
            map_->start() != ts::kInvalidNode && !map_->targets().empty()) {
            planSingleRouteInternal(false);
        } else if (lastPlanKind_ == LastPlanKind::RoundTrip && map_ != nullptr &&
                   map_->start() != ts::kInvalidNode && !map_->targets().empty()) {
            planRoundTripInternal(false);
        } else {
            refreshQuickRoutes();
        }
    });
    connect(map_, &MapView::nodeClicked, this, &MainWindow::onMapClicked);
    connect(map_, &MapView::facilitySetAsStart, this, [this](int nodeId) {
        if (nodeId < 0 || nodeId >= service_.graph().nodeCount()) return;
        commitSelection(nodeId, map_->targets());
        log(QStringLiteral("已将设施设为起点：%1")
                .arg(QString::fromStdString(service_.graph().node(nodeId).name)));
    });
    connect(map_, &MapView::facilitySetAsEnd, this, [this](int nodeId) {
        if (nodeId < 0 || nodeId >= service_.graph().nodeCount()) return;
        ts::NodeId s = map_->start();
        ts::ArrayList<ts::NodeId> targets = map_->targets();
        if (s == ts::kInvalidNode) {
            commitSelection(nodeId, targets);
            log(QStringLiteral("当前未设起点，已将该设施设为起点：%1")
                    .arg(QString::fromStdString(service_.graph().node(nodeId).name)));
            return;
        }
        if (targets.empty()) {
            targets.pushBack(nodeId);
        } else {
            targets[targets.size() - 1] = nodeId;
        }
        commitSelection(s, targets);
        log(QStringLiteral("已将设施设为终点：%1")
                .arg(QString::fromStdString(service_.graph().node(nodeId).name)));
    });
    connect(map_, &MapView::facilityAddWaypoint, this, [this](int nodeId) {
        addWaypoint(nodeId);
    });
    connect(singleBtn, &QPushButton::clicked, this, &MainWindow::planSingleRoute);
    connect(tripBtn, &QPushButton::clicked, this, &MainWindow::planRoundTrip);
    connect(cmpBtn, &QPushButton::clicked, this, &MainWindow::runAlgorithmCompare);
    connect(benchBtn, &QPushButton::clicked, this, &MainWindow::runBatchBenchmark);
    connect(clearBtn, &QPushButton::clicked, this, &MainWindow::clearSelection);
    connect(poiBtn, &QPushButton::clicked, this, &MainWindow::useSelectedPoiAsTarget);
    connect(poiList_, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) { (void)item; useSelectedPoiAsTarget(); });

    // 起终点输入框：下拉选中或回车即生效
    connect(originCombo_, &QComboBox::activated, this, [this](int) { applyPlaceFromCombo(1); });
    connect(destCombo_, &QComboBox::activated, this, [this](int) { applyPlaceFromCombo(2); });
    connect(originCombo_->lineEdit(), &QLineEdit::returnPressed, this,
            [this]() { applyPlaceFromCombo(1); });
    connect(destCombo_->lineEdit(), &QLineEdit::returnPressed, this,
            [this]() { applyPlaceFromCombo(2); });

    // 地图拾取与撤销
    connect(originPickBtn_, &QPushButton::clicked, this, [this]() { beginPick(1); });
    connect(destPickBtn_, &QPushButton::clicked, this, [this]() { beginPick(2); });
    connect(undoBtn_, &QPushButton::clicked, this, &MainWindow::undoSelection);
    auto* undoSc = new QShortcut(QKeySequence::Undo, this);
    connect(undoSc, &QShortcut::activated, this, &MainWindow::undoSelection);
    auto* escSc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escSc, &QShortcut::activated, this, [this]() {
        if (pickMode_ != 0) {
            endPick();
            log(QStringLiteral("已取消地图选点。"));
        }
    });

    onTimeChanged(timeSlider_->value());
    log(QStringLiteral("就绪：点「热门路线」一键出发，或在地图上选点、输入地点名规划路线。"));
}

void MainWindow::focusAttraction(const QString& name,
                                 const QString& region,
                                 double wgsLat,
                                 double wgsLon,
                                 bool isCampus) {
    if (!map_) return;
    // 1. 优先匹配已校准的预置景区/校园（名称 + 经纬度地理距离校验）：
    //    命中后直接使用导航页中已经修正好的中心坐标、缩放层级与大画幅网格（如青海湖二郎剑、
    //    黄山完整核心景区、西湖、九寨沟、神农架、长白山、天山天池等），确保推荐/检索双击跳转
    //    与导航页直接切换所见地图 100% 一致，不再被目录中的粗糙坐标或小画幅覆盖。
    const int matched =
        travel::ui::matchPresetSiteIndex(name, region, wgsLat, wgsLon, isCampus);
    if (matched >= 0 && siteCombo_ && siteRegionCombo_) {
        const QString matchedRegion =
            QString::fromStdString(ts::Dataset::siteInfo(matched).region);
        for (int i = 0; i < siteRegionCombo_->count(); ++i) {
            if (siteRegionCombo_->itemData(i).toString() == matchedRegion) {
                const QSignalBlocker blocker(siteRegionCombo_);
                siteRegionCombo_->setCurrentIndex(i);
                break;
            }
        }
        rebuildSiteCombo(matched);
        activateSiteFromCombo();
        const QString siteLabel = QString::fromStdString(service_.site().name);
        log(QStringLiteral("已匹配预置校准景区「%1」（来源：%2），同步加载完整地图与路网")
                .arg(siteLabel, name));
        return;
    }

    // 2. 非预置景点且坐标有效（中国境内真实经纬度）：走精准 GCJ-02 实时定位
    if (wgsLat > 15.0 && wgsLat < 55.0 && wgsLon > 70.0 && wgsLon < 140.0) {
        if (siteCombo_ && siteRegionCombo_) {
            // 确保 service_ 的站点类型（景区 vs 校园）与目标一致，
            // 避免从高校切到任意景区时界面暂留/回退成某所学校的路网和教学楼地标。
            const bool curIsCampus = (service_.site().kind == ts::SiteKind::Campus);
            if (curIsCampus != isCampus) {
                service_.selectSite(isCampus ? 100 : 0);
            }
            {
                const QSignalBlocker blocker(siteRegionCombo_);
                siteRegionCombo_->setCurrentIndex(0);
            }
            rebuildSiteCombo(-1);  // 内部已屏蔽信号，不会误切路网
            const QSignalBlocker blocker(siteCombo_);
            const QString customLabel = region.isEmpty()
                                            ? QStringLiteral("★ 实时定位：%1").arg(name)
                                            : QStringLiteral("★ 实时定位：%1（%2）").arg(name, region);
            siteCombo_->addItem(customLabel, -1);
            siteCombo_->setCurrentIndex(siteCombo_->count() - 1);
        }
        rebuildPlaceLists();
        refreshPoiList();
        refreshStatus();
        refreshQuickRoutes();
        map_->setStart(ts::kInvalidNode);
        ts::ArrayList<ts::NodeId> empty;
        map_->setTargets(empty);
        map_->clearOverlay();
        history_.clear();
        hasPlanned_ = false;
        lastPlanKind_ = LastPlanKind::None;
        service_.setSiteKind(isCampus ? ts::SiteKind::Campus : ts::SiteKind::Scenic);
        updateMetricComboLabels();
        if (undoBtn_ != nullptr) undoBtn_->setEnabled(false);
        if (stepsToggle_ != nullptr) stepsToggle_->setVisible(false);
        if (stepsList_ != nullptr) {
            stepsList_->clear();
            stepsList_->setVisible(false);
        }
        updateEtaCard(
            QStringLiteral("已精准定位：%1").arg(name),
            QStringLiteral("GCJ-02 纠偏"),
            region.isEmpty() ? QStringLiteral("真实坐标") : region,
            QStringLiteral("WGS-84 (%1, %2) 已纠偏至高德火星坐标，正在提取周边真实道路")
                .arg(wgsLat, 0, 'f', 4)
                .arg(wgsLon, 0, 'f', 4),
            QStringLiteral("点击地图上任意道路或地标即可开始导航规划"));
        map_->setCustomGeoTarget(name, wgsLat, wgsLon, isCampus, true);
        refreshRoutePinsCard();
        log(QStringLiteral("精准定位真实景点：%1（%2）WGS-84(%3, %4) -> GCJ-02")
                .arg(name, region)
                .arg(wgsLat, 0, 'f', 5)
                .arg(wgsLon, 0, 'f', 5));
        return;
    }
    selectSiteByKeyword(name);
}

bool MainWindow::applyAgentPlan(const ts::ItineraryConstraints& constraints,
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
                                const QString& seqText) {
    if (map_ == nullptr || siteIndex < 0 || siteIndex >= ts::Dataset::siteCount()) return false;

    // 1) 同步地区下拉与目标园区
    if (siteRegionCombo_ != nullptr) {
        const QString matchedRegion = QString::fromStdString(ts::Dataset::siteInfo(siteIndex).region);
        for (int r = 0; r < siteRegionCombo_->count(); ++r) {
            if (siteRegionCombo_->itemData(r).toString() == matchedRegion) {
                const QSignalBlocker blocker(siteRegionCombo_);
                siteRegionCombo_->setCurrentIndex(r);
                break;
            }
        }
    }
    rebuildSiteCombo(siteIndex);
    activateSiteFromCombo();

    // 2) 同步时间轴与交通策略
    setClockHours(departHour);
    setMetricStrategy(metricIndex);

    // 3) 若节点编号在当前图内有效，立即打针并渲染路径
    const int nodeCnt = service_.graph().nodeCount();
    bool pathValid = (startNode >= 0 && startNode < nodeCnt && fullPath.size() >= 2);
    if (pathValid) {
        for (int i = 0; i < fullPath.size(); ++i) {
            if (fullPath[i] < 0 || fullPath[i] >= nodeCnt) {
                pathValid = false;
                break;
            }
        }
    }

    if (pathValid) {
        ts::ArrayList<ts::NodeId> validTargets;
        for (int i = 0; i < waypoints.size(); ++i) {
            if (waypoints[i] >= 0 && waypoints[i] < nodeCnt) {
                validTargets.pushBack(waypoints[i]);
            }
        }
        commitSelection(startNode, validTargets);
        map_->showRoundTripPath(fullPath, fullModes, metricIndex == 2);
        hasPlanned_ = true;
        lastPlanKind_ = LastPlanKind::RoundTrip;
        updateEmptyState();
        refreshStepsList(fullPath, &fullModes);
        updateEtaCard(title, fmtTime(totalTravelSeconds), fmtKm(totalDistance), meta, seqText);
        log(QStringLiteral("已投射 AI 可执行行程：%1\n  %2\n  %3")
                .arg(title, meta, seqText));
    } else {
        // 当前图可能已被真实路网替换，直接在当前图上用同一份约束重新求解
        const ts::AgentPlanResult replan = ts::ItineraryAgent::solveOnService(service_, constraints);
        if (!replan.ok) {
            log(QStringLiteral("AI 行程在当前图上重算失败：%1")
                    .arg(QString::fromStdString(replan.error)));
            return false;
        }
        commitSelection(replan.startNode, replan.waypointNodes);
        map_->showRoundTripPath(replan.primary.fullPath, replan.primary.fullModes, metricIndex == 2);
        hasPlanned_ = true;
        lastPlanKind_ = LastPlanKind::RoundTrip;
        updateEmptyState();
        refreshStepsList(replan.primary.fullPath, &replan.primary.fullModes);
        QStringList seq;
        for (int i = 0; i < replan.stopNames.size(); ++i) {
            seq.append(QString::fromStdString(replan.stopNames[i]));
        }
        updateEtaCard(title,
                      fmtTime(replan.primary.totalTravelSeconds),
                      fmtKm(replan.primary.totalDistance),
                      QStringLiteral("%1 · 已对齐当前真实路网")
                          .arg(QString::fromStdString(replan.chosenAlgorithmName)),
                      QStringLiteral("行程顺序：%1").arg(seq.join(QStringLiteral(" -> "))));
        log(QStringLiteral("已将 AI 行程直接求解于当前路网：%1（%2）")
                .arg(title, QString::fromStdString(replan.chosenAlgorithmName)));
    }

    // 4) 记录约束，待高德真实路网异步提取完毕后自动重新映射
    hasActiveAgentPlan_ = true;
    activeAgentSiteIndex_ = siteIndex;
    activeAgentConstraints_ = constraints;
    return true;
}

bool MainWindow::selectSiteByKeyword(const QString& keyword) {
    const QString k = keyword.trimmed();
    if (k.isEmpty() || !siteCombo_) return false;
    for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
        const QString name = QString::fromStdString(ts::Dataset::siteInfo(i).name);
        if (name.contains(k, Qt::CaseInsensitive) || k.contains(name, Qt::CaseInsensitive)) {
            // 园区可能被当前地区过滤掉：先把地区切到它所在的城市
            if (siteRegionCombo_ != nullptr) {
                const QString matchedRegion = QString::fromStdString(ts::Dataset::siteInfo(i).region);
                for (int r = 0; r < siteRegionCombo_->count(); ++r) {
                    if (siteRegionCombo_->itemData(r).toString() == matchedRegion) {
                        const QSignalBlocker blocker(siteRegionCombo_);
                        siteRegionCombo_->setCurrentIndex(r);
                        break;
                    }
                }
            }
            rebuildSiteCombo(i);
            activateSiteFromCombo();
            return true;
        }
    }
    return false;
}

void MainWindow::applyZoomSteps(int steps) {
    if (map_ == nullptr || steps == 0) return;
    for (int i = 0; i < std::abs(steps); ++i) {
        if (steps > 0) {
            map_->zoomIn();
        } else {
            map_->zoomOut();
        }
    }
}

void MainWindow::setMapLayer(int modeIndex) {
    MapLayerMode mode = MapLayerMode::Amap2D;
    if (modeIndex == 1) mode = MapLayerMode::AmapSatellite;
    else if (modeIndex == 2) mode = MapLayerMode::Schematic;

    if (layer2dBtn_ && layerSatBtn_ && layerVecBtn_) {
        layer2dBtn_->setProperty("role", modeIndex == 0 ? QStringLiteral("primary") : QStringLiteral("secondary"));
        layerSatBtn_->setProperty("role", modeIndex == 1 ? QStringLiteral("accent") : QStringLiteral("secondary"));
        layerVecBtn_->setProperty("role", modeIndex == 2 ? QStringLiteral("purple") : QStringLiteral("secondary"));
        for (QPushButton* b : {layer2dBtn_, layerSatBtn_, layerVecBtn_}) {
            b->style()->unpolish(b);
            b->style()->polish(b);
        }
    }
    if (map_) {
        map_->setLayerMode(mode);
    }
}

void MainWindow::setMetricStrategy(int index) {
    if (metricCombo_ == nullptr) return;
    if (index >= 0 && index < metricCombo_->count()) {
        metricCombo_->setCurrentIndex(index);
    }
}

void MainWindow::setClockHours(double hours) {
    if (timeSlider_ == nullptr) return;
    const int v = qBound(timeSlider_->minimum(), static_cast<int>(hours * 10.0 + 0.5),
                         timeSlider_->maximum());
    timeSlider_->setValue(v);
}

void MainWindow::updateMetricComboLabels() {
    if (metricCombo_ == nullptr || metricCombo_->count() < 3) return;
    const bool isCampus =
        (map_ != nullptr ? map_->isCampusTarget()
                         : (service_.site().kind == ts::SiteKind::Campus));
    metricCombo_->setItemText(
        2, isCampus ? QStringLiteral("混合交通最快（步行+自行车）")
                    : QStringLiteral("混合交通最快（步行+电瓶车）"));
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
    const int mm = static_cast<int>((hours - hh) * 60 + 0.5) % 60;
    const double clk = hours * 3600.0;

    // 实时统计当前路网各拥堵等级的实际路段占比，替代原先全图统一的伪高峰标签
    const ts::DirectedGraph& g = service_.graph();
    const int edgeTotal = g.edgeCount();
    int smoothCnt = 0, slowCnt = 0, jamCnt = 0;
    for (int e = 0; e < edgeTotal; ++e) {
        const double c = g.congestion(e, clk);
        if (c >= 0.76) {
            ++smoothCnt;
        } else if (c >= 0.56) {
            ++slowCnt;
        } else {
            ++jamCnt;
        }
    }
    if (edgeTotal > 0) {
        const int jamPct = (jamCnt * 100 + edgeTotal / 2) / edgeTotal;
        const int slowPct = (slowCnt * 100 + edgeTotal / 2) / edgeTotal;
        const int smoothPct = qMax(0, 100 - jamPct - slowPct);
        timeLabel_->setText(
            QStringLiteral("时间：%1:%2  ·  拥堵 %3% · 缓行 %4% · 畅通 %5%")
                .arg(hh, 2, 10, QLatin1Char('0'))
                .arg(mm, 2, 10, QLatin1Char('0'))
                .arg(jamPct)
                .arg(slowPct)
                .arg(smoothPct));
    } else {
        timeLabel_->setText(QStringLiteral("时间：%1:%2")
                                .arg(hh, 2, 10, QLatin1Char('0'))
                                .arg(mm, 2, 10, QLatin1Char('0')));
    }
    map_->updateCongestion(clk);

    // 拖动时间轴时若已有规划路线，即时随路况动态重算并刷新地图与预计用时（静默不刷屏日志）
    if (lastPlanKind_ == LastPlanKind::Single && map_->start() != ts::kInvalidNode &&
        !map_->targets().empty()) {
        planSingleRouteInternal(true);
    } else if (lastPlanKind_ == LastPlanKind::RoundTrip && map_->start() != ts::kInvalidNode &&
               !map_->targets().empty()) {
        planRoundTripInternal(true);
    }
}

void MainWindow::onRoadLayerStitched(const QImage& stitchedRoadLayer, double metersPerPx,
                                      const QPointF& worldOrigin, int siteIndex) {
    if (siteIndex != service_.siteIndex()) return;
    ts::SiteInfo extractSite = service_.site();
    extractSite.kind = map_->isCampusTarget() ? ts::SiteKind::Campus : ts::SiteKind::Scenic;
    if (!map_->focusLabel().isEmpty()) {
        extractSite.name = map_->focusLabel().toStdString();
    }
    ts::DirectedGraph extractedGraph;
    ts::ArrayList<ts::PoiInfo> extractedPois;
    if (!travel::ui::MapRoadExtractor::extractFromRoadOnlyLayer(
            stitchedRoadLayer, metersPerPx, extractSite, &extractedGraph, &extractedPois)) {
        // 提取失败（偏远景点没有高德路网覆盖、或是整块水面）不能静默 return：
        // 那样界面上停在 Dataset 生成的模拟网格，用户会以为「这个景点的路网就是这样」。
        const QString focus = map_->focusLabel();
        const QString tag = focus.isEmpty() ? QString::fromStdString(service_.site().name) : focus;
        updateEtaCard(QStringLiteral("已定位：%1").arg(tag),
                      QStringLiteral("该景点暂无真实路网"),
                      QStringLiteral("以下为示意路网"),
                      QStringLiteral("高德纯路网图层在此区域没有可提取的道路骨架，已回退为示意路网"),
                      QStringLiteral("可继续规划路线查看效果，或切换到其他景点"));
        log(QStringLiteral("「%1」未提取到真实路网（该区域无高德路网覆盖），已回退示意路网")
                .arg(tag));
        map_->acceptFallbackGraph();
        return;
    }
    // 提取器给出的节点坐标以「拼图左上角」为原点，而卫星/平面瓦片是按
    // gridOrigin + 像素偏移摆放的。两者原点不同，直接使用就会让路网整体
    // 相对影像平移——这正是「部分景点路网与卫星图对不上」的原因。
    // 场景坐标是 (x, -y)，换算是 (x + ox, -y + oy)，即节点自身 x += ox、y -= oy。
    if (!worldOrigin.isNull() && extractedGraph.nodeCount() > 0) {
        for (int i = 0; i < extractedGraph.nodeCount(); ++i) {
            auto& n = extractedGraph.mutableNode(i);
            const QPointF scene =
                travel::ui::stitchLocalToScene(n.x, n.y, worldOrigin.x(), worldOrigin.y());
            n.x = scene.x();
            n.y = -scene.y();
        }
    }
    service_.applyCustomGraph(std::move(extractedGraph), std::move(extractedPois));
    service_.setSiteKind(extractSite.kind);
    updateMetricComboLabels();
    // 若当前聚焦在应用一传来的真实景点，自动把距该景点最近的真实路口重命名为该景点名，方便直接选为起终点！
    // 仅在主连通分量（与已有 POI 连通）内选最近路口，避免吸附到孤立支线导致路径不可达。
    if (!map_->focusLabel().isEmpty() && service_.graph().nodeCount() > 0) {
        const auto& g = service_.graph();
        std::vector<uint8_t> inMainComp(static_cast<size_t>(g.nodeCount()), 0);
        bool hasMainSeed = false;
        if (!service_.pois().empty()) {
            const int seed = service_.pois()[0].nodeId;
            if (seed >= 0 && seed < g.nodeCount()) {
                hasMainSeed = true;
                std::vector<std::vector<int>> adj(static_cast<size_t>(g.nodeCount()));
                for (int e = 0; e < g.edgeCount(); ++e) {
                    const auto& ed = g.edge(e);
                    if (ed.u >= 0 && ed.u < g.nodeCount() && ed.v >= 0 && ed.v < g.nodeCount()) {
                        adj[static_cast<size_t>(ed.u)].push_back(ed.v);
                        adj[static_cast<size_t>(ed.v)].push_back(ed.u);
                    }
                }
                std::vector<int> q{seed};
                inMainComp[static_cast<size_t>(seed)] = 1;
                for (size_t h = 0; h < q.size(); ++h) {
                    const int u = q[h];
                    for (int v : adj[static_cast<size_t>(u)]) {
                        if (!inMainComp[static_cast<size_t>(v)]) {
                            inMainComp[static_cast<size_t>(v)] = 1;
                            q.push_back(v);
                        }
                    }
                }
            }
        }
        const QPointF fp = map_->focusScenePos();
        int nearestId = -1;
        double bestD = 1e18;
        for (int i = 0; i < g.nodeCount(); ++i) {
            if (hasMainSeed && !inMainComp[static_cast<size_t>(i)]) continue;
            const auto& n = g.node(i);
            const double d = std::hypot(n.x - fp.x(), -n.y - fp.y());
            if (d < bestD) {
                bestD = d;
                nearestId = i;
            }
        }
        if (nearestId >= 0) {
            ts::DirectedGraph gCopy = service_.graph();
            ts::ArrayList<ts::PoiInfo> pCopy = service_.pois();
            const std::string focusName = map_->focusLabel().toStdString();
            gCopy.mutableNode(nearestId).name = focusName + "（核心入口）";
            gCopy.mutableNode(nearestId).kind = ts::NodeKind::Attraction;
            ts::PoiInfo centerPoi;
            centerPoi.nodeId = nearestId;
            centerPoi.name = focusName + "（核心入口）";
            centerPoi.category = "当前目标景点";
            centerPoi.kind = ts::NodeKind::Attraction;
            centerPoi.rating = 4.9;
            centerPoi.heat = 9999;
            pCopy.pushBack(centerPoi);
            service_.applyCustomGraph(std::move(gCopy), std::move(pCopy));
        }
    }
    map_->setStart(ts::kInvalidNode);
    ts::ArrayList<ts::NodeId> empty;
    map_->setTargets(empty);
    map_->onGraphReplaced();
    history_.clear();
    hasPlanned_ = false;
    lastPlanKind_ = LastPlanKind::None;
    rebuildPlaceLists();
    refreshPoiList();
    refreshStatus();
    refreshRoutePinsCard();
    refreshQuickRoutes();
    if (!map_->focusLabel().isEmpty()) {
        updateEtaCard(
            QStringLiteral("已精准定位：%1").arg(map_->focusLabel()),
            QStringLiteral("真实路网就绪"),
            QStringLiteral("%1 节点 · %2 边")
                .arg(service_.graph().nodeCount())
                .arg(service_.graph().arcCount()),
            QStringLiteral("已沿高德纯路网图层提取周边真实道路，路线 100% 贴合实地街道"),
            QStringLiteral("点击地图或左下角「%1（核心入口）」即可设置起终点规划路线")
                .arg(map_->focusLabel()));
    }
    onTimeChanged(timeSlider_->value());
    log(QStringLiteral("已从高德纯路网图层提取真实道路骨架：节点 %1 · 有向边 %2 · 地标 %3（100% 沿真实道路）")
            .arg(service_.graph().nodeCount())
            .arg(service_.graph().arcCount())
            .arg(service_.pois().size()));
    if (pendingDemoAfterExtract_) {
        pendingDemoAfterExtract_ = false;
        runDemo();
    } else if (hasActiveAgentPlan_ && siteIndex == activeAgentSiteIndex_) {
        const ts::AgentPlanResult replan =
            ts::ItineraryAgent::solveOnService(service_, activeAgentConstraints_);
        if (replan.ok) {
            const int metricIdx = (activeAgentConstraints_.metric == ts::Metric::Distance) ? 0
                                : (activeAgentConstraints_.metric == ts::Metric::Time) ? 1 : 2;
            commitSelection(replan.startNode, replan.waypointNodes);
            map_->showRoundTripPath(replan.primary.fullPath, replan.primary.fullModes,
                                    metricIdx == 2);
            hasPlanned_ = true;
            lastPlanKind_ = LastPlanKind::RoundTrip;
            updateEmptyState();
            refreshStepsList(replan.primary.fullPath, &replan.primary.fullModes);
            QStringList seq;
            for (int i = 0; i < replan.stopNames.size(); ++i) {
                seq.append(QString::fromStdString(replan.stopNames[i]));
            }
            updateEtaCard(
                QStringLiteral("AI 行程 Agent · %1（真实路网）")
                    .arg(QString::fromStdString(service_.site().name)),
                fmtTime(replan.primary.totalTravelSeconds),
                fmtKm(replan.primary.totalDistance),
                QStringLiteral("%1 · %2 站 · 得分 %3")
                    .arg(QString::fromStdString(replan.chosenAlgorithmName))
                    .arg(replan.waypointNodes.size())
                    .arg(replan.primary.totalReward, 0, 'f', 1),
                QStringLiteral("行程顺序：%1").arg(seq.join(QStringLiteral(" -> "))));
            log(QStringLiteral("已自动将 AI 行程重映射至高德真实路网（%1 站，%.1f m）。")
                    .arg(replan.waypointNodes.size())
                    .arg(replan.primary.totalDistance));
        }
    }
}

void MainWindow::rebuildSiteRegionCombo() {
    if (siteRegionCombo_ == nullptr) return;
    // 220 个园区只覆盖 30 余个城市：按城市汇总数量，供「当前地区」下拉使用
    QMap<QString, int> counts;
    for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
        counts[QString::fromStdString(ts::Dataset::siteInfo(i).region)] += 1;
    }
    const QSignalBlocker blocker(siteRegionCombo_);
    siteRegionCombo_->clear();
    siteRegionCombo_->addItem(QStringLiteral("全部地区（%1）").arg(ts::Dataset::siteCount()),
                              QString());
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        siteRegionCombo_->addItem(QStringLiteral("%1（%2）").arg(it.key()).arg(it.value()), it.key());
    }
}

void MainWindow::rebuildSiteCombo(int keepSiteIndex) {
    if (siteCombo_ == nullptr) return;
    const QString region = siteRegionCombo_ != nullptr
                               ? siteRegionCombo_->currentData().toString()
                               : QString();
    int restore = -1;
    {
        const QSignalBlocker blocker(siteCombo_);
        siteCombo_->clear();
        int seq = 0;
        for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
            const ts::SiteInfo info = ts::Dataset::siteInfo(i);
            const QString siteRegion = QString::fromStdString(info.region);
            if (!region.isEmpty() && siteRegion != region) continue;
            ++seq;
            siteCombo_->addItem(QStringLiteral("%1. %2（%3）")
                                    .arg(seq, 2, 10, QLatin1Char('0'))
                                    .arg(QString::fromStdString(info.name))
                                    .arg(info.kind == ts::SiteKind::Campus ? QStringLiteral("校园")
                                                                           : QStringLiteral("景区")),
                                i);
            if (i == keepSiteIndex) restore = siteCombo_->count() - 1;
        }
        siteCombo_->setCurrentIndex(restore >= 0 ? restore : 0);
    }
    siteCombo_->setEnabled(siteCombo_->count() > 0);
}

void MainWindow::activateSiteFromCombo() {
    if (siteCombo_ == nullptr) return;
    onSiteChanged(siteCombo_->currentIndex());
}

bool MainWindow::selectRegion(const QString& region) {
    if (siteRegionCombo_ == nullptr) return false;
    int target = 0;
    if (!region.isEmpty()) {
        target = -1;
        for (int i = 0; i < siteRegionCombo_->count(); ++i) {
            const QString data = siteRegionCombo_->itemData(i).toString();
            if (!data.isEmpty() && (data == region || data.startsWith(region) || region.startsWith(data))) {
                target = i;
                break;
            }
        }
        if (target < 0) return false;
    }
    {
        const QSignalBlocker blocker(siteRegionCombo_);
        siteRegionCombo_->setCurrentIndex(target);
    }
    rebuildSiteCombo(-1);
    activateSiteFromCombo();
    return true;
}

void MainWindow::onSiteChanged(int index) {
    if (siteCombo_ == nullptr || index < 0 || index >= siteCombo_->count()) return;
    const int siteIndex = siteCombo_->itemData(index).toInt();
    // 负数/无 data 的是「★ 实时定位」临时条目：不切换路网，只保留地图上的精准定位
    if (siteIndex < 0) return;
    // 选回预置园区后，顺手清掉末尾残留的临时定位条目（重建下拉时也会自动清空）
    if (siteCombo_->count() > 1 && !siteCombo_->itemData(siteCombo_->count() - 1).isValid()) {
        const QSignalBlocker blocker(siteCombo_);
        siteCombo_->removeItem(siteCombo_->count() - 1);
    }
    if (!service_.selectSite(siteIndex)) return;
    if (siteIndex != activeAgentSiteIndex_) {
        hasActiveAgentPlan_ = false;
        activeAgentSiteIndex_ = -1;
    }
    endPick();
    history_.clear();
    hasPlanned_ = false;
    lastPlanKind_ = LastPlanKind::None;
    // setService() 内部会清除 customGeoActive_ 并触发一次完整 rebuild()；
    // 不再先调 clearCustomGeoTarget()，避免两次连续 rebuild() 互相冲掉瓦片请求。
    map_->setService(&service_);
    updateMetricComboLabels();
    map_->setStart(ts::kInvalidNode);
    ts::ArrayList<ts::NodeId> empty;
    map_->setTargets(empty);
    rebuildPlaceLists();
    refreshPoiList();
    refreshStatus();
    refreshRoutePinsCard();
    updateEtaCard(QStringLiteral("尚未规划路线"), QStringLiteral("-- 分钟"), QStringLiteral("-- 米"),
                  QStringLiteral("已切换至 %1，点选起点和终点即可规划")
                      .arg(QString::fromStdString(service_.site().name)),
                  QStringLiteral("支持单点导航与多点回路游览"));
    refreshQuickRoutes();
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

void MainWindow::refreshRoutePinsCard() {
    if (originCombo_ == nullptr || destCombo_ == nullptr) return;
    const ts::DirectedGraph& g = service_.graph();
    syncingPins_ = true;

    const ts::NodeId s = map_->start();
    if (s >= 0 && s < g.nodeCount()) {
        const QString name = QString::fromStdString(g.node(s).name);
        const int idx = originCombo_->findText(name, Qt::MatchExactly);
        if (idx >= 0) {
            originCombo_->setCurrentIndex(idx);
        } else {
            originCombo_->setCurrentIndex(-1);
            originCombo_->setEditText(name);
        }
    } else {
        originCombo_->setCurrentIndex(-1);
        originCombo_->setEditText(QString());
    }

    const ts::ArrayList<ts::NodeId>& targets = map_->targets();
    if (targets.empty()) {
        destCombo_->setCurrentIndex(-1);
        destCombo_->setEditText(QString());
    } else if (targets.size() == 1) {
        const ts::NodeId t = targets[0];
        const QString name = (t >= 0 && t < g.nodeCount())
                                 ? QString::fromStdString(g.node(t).name)
                                 : QString();
        const int idx = destCombo_->findText(name, Qt::MatchExactly);
        if (idx >= 0) {
            destCombo_->setCurrentIndex(idx);
        } else {
            destCombo_->setCurrentIndex(-1);
            destCombo_->setEditText(name);
        }
    } else {
        destCombo_->setCurrentIndex(-1);
        destCombo_->setEditText(QStringLiteral("%1 等 %2 站")
                                    .arg(QString::fromStdString(g.node(targets[0]).name))
                                    .arg(targets.size()));
    }

    syncingPins_ = false;
    if (undoBtn_ != nullptr) undoBtn_->setEnabled(!history_.empty());
}

void MainWindow::updateEtaCard(const QString& title,
                               const QString& timeText,
                               const QString& distText,
                               const QString& metaText,
                               const QString& seqText) {
    if (!etaTitleLabel_) return;
    etaTitleLabel_->setText(title);
    etaTimeLabel_->setText(timeText);
    etaDistLabel_->setText(distText);
    etaMetaLabel_->setText(metaText);
    etaSeqLabel_->setText(seqText);
}

void MainWindow::log(const QString& text) {
    log_->appendPlainText(text);
}

void MainWindow::onMapClicked(int nodeId) {
    if (nodeId < 0 || nodeId >= service_.graph().nodeCount()) return;
    const QString name = QString::fromStdString(service_.graph().node(nodeId).name);

    // 拾取模式：这一下专门用来设置起点或终点，设完自动退出
    if (pickMode_ == 1) {
        commitSelection(nodeId, map_->targets());
        endPick();
        log(QStringLiteral("起点已设为：%1").arg(name));
        return;
    }
    if (pickMode_ == 2) {
        const ts::NodeId s = map_->start();
        if (s == ts::kInvalidNode) {
            ts::ArrayList<ts::NodeId> none;
            commitSelection(nodeId, none);
            endPick();
            log(QStringLiteral("已设为起点：%1（请再选终点）").arg(name));
            return;
        }
        ts::ArrayList<ts::NodeId> targets = map_->targets();
        if (targets.empty()) {
            targets.pushBack(nodeId);
        } else {
            targets[targets.size() - 1] = nodeId;  // 已有终点则替换，避免越点越多
        }
        commitSelection(s, targets);
        endPick();
        log(QStringLiteral("终点已设为：%1").arg(name));
        return;
    }

    if (map_->start() == ts::kInvalidNode) {
        commitSelection(nodeId, map_->targets());
        log(QStringLiteral("起点：%1").arg(name));
        return;
    }
    addWaypoint(nodeId);
}

void MainWindow::addWaypoint(ts::NodeId nodeId) {
    if (nodeId < 0 || nodeId >= service_.graph().nodeCount()) return;
    ts::ArrayList<ts::NodeId> targets = map_->targets();
    if (targets.size() >= 12) {
        log(QStringLiteral("途经点已达上限 12 个。"));
        return;
    }
    targets.pushBack(nodeId);
    commitSelection(map_->start(), targets);
    log(QStringLiteral("途经点 %1：%2")
            .arg(targets.size())
            .arg(QString::fromStdString(service_.graph().node(nodeId).name)));
}

void MainWindow::commitSelection(ts::NodeId start, const ts::ArrayList<ts::NodeId>& targets) {
    if (map_ == nullptr) return;
    // 记录回退点（最多保留 24 步）
    if (history_.size() >= 24) {
        for (int i = 1; i < history_.size(); ++i) history_[i - 1] = history_[i];
        history_.popBack();
    }
    PinSnapshot snap;
    snap.start = map_->start();
    snap.targets = map_->targets();
    history_.pushBack(snap);

    map_->setStart(start);
    map_->setTargets(targets);
    refreshRoutePinsCard();
    if (undoBtn_ != nullptr) undoBtn_->setEnabled(true);
}

void MainWindow::undoSelection() {
    if (history_.empty()) {
        log(QStringLiteral("没有可撤销的选点操作。"));
        return;
    }
    const PinSnapshot snap = history_.back();
    history_.popBack();
    map_->setStart(snap.start);
    map_->setTargets(snap.targets);
    map_->clearOverlay();
    lastPlanKind_ = LastPlanKind::None;
    refreshRoutePinsCard();
    if (undoBtn_ != nullptr) undoBtn_->setEnabled(!history_.empty());
    log(QStringLiteral("已撤销上一步选点。"));
}

void MainWindow::beginPick(int mode) {
    if (mode != 1 && mode != 2) return;
    pickMode_ = mode;
    if (map_ != nullptr) map_->setPickMode(mode);
    if (pickBanner_ != nullptr) {
        pickBanner_->setText(mode == 1
                                 ? QStringLiteral("现在在地图上点一下，即可指定【起点】（Esc 取消）")
                                 : QStringLiteral("现在在地图上点一下，即可指定【终点】（Esc 取消）"));
        pickBanner_->setVisible(true);
    }
    for (QPushButton* b : {originPickBtn_, destPickBtn_}) {
        if (b == nullptr) continue;
        b->setStyleSheet(QStringLiteral("QPushButton { padding:1px 5px; font-size:12px; }"));
    }
    QPushButton* active = (mode == 1) ? originPickBtn_ : destPickBtn_;
    if (active != nullptr) {
        active->setStyleSheet(
            QStringLiteral("QPushButton { background:#1d4ed8; color:#ffffff; border:1px solid #1d4ed8;"
                           "border-radius:8px; font-size:12px; padding:1px 6px; }"));
    }
}

void MainWindow::endPick() {
    pickMode_ = 0;
    if (map_ != nullptr) map_->setPickMode(0);
    if (pickBanner_ != nullptr) pickBanner_->setVisible(false);
    for (QPushButton* b : {originPickBtn_, destPickBtn_}) {
        if (b == nullptr) continue;
        b->setStyleSheet(QStringLiteral("QPushButton { padding:1px 5px; font-size:12px; }"));
    }
}

void MainWindow::rebuildPlaceLists() {
    if (originCombo_ == nullptr || destCombo_ == nullptr) return;
    syncingPins_ = true;
    const auto& pois = service_.pois();
    for (QComboBox* c : {originCombo_, destCombo_}) {
        c->clear();
        for (int i = 0; i < pois.size(); ++i) {
            c->addItem(QString::fromStdString(pois[i].name), pois[i].nodeId);
        }
    }
    syncingPins_ = false;
}

ts::NodeId MainWindow::resolvePlace(const QString& text) const {
    const QString k = text.trimmed();
    if (k.isEmpty()) return ts::kInvalidNode;

    const auto& pois = service_.pois();
    for (int i = 0; i < pois.size(); ++i) {
        if (QString::fromStdString(pois[i].name).compare(k, Qt::CaseInsensitive) == 0) {
            return pois[i].nodeId;
        }
    }
    for (int i = 0; i < pois.size(); ++i) {
        const QString n = QString::fromStdString(pois[i].name);
        if (n.contains(k, Qt::CaseInsensitive) || k.contains(n, Qt::CaseInsensitive)) {
            return pois[i].nodeId;
        }
    }

    const ts::DirectedGraph& g = service_.graph();
    for (int i = 0; i < g.nodeCount(); ++i) {
        const QString n = QString::fromStdString(g.node(i).name);
        if (n.isEmpty()) continue;
        if (n.compare(k, Qt::CaseInsensitive) == 0) return i;
    }
    for (int i = 0; i < g.nodeCount(); ++i) {
        const QString n = QString::fromStdString(g.node(i).name);
        if (n.isEmpty()) continue;
        if (n.contains(k, Qt::CaseInsensitive) || k.contains(n, Qt::CaseInsensitive)) return i;
    }
    return ts::kInvalidNode;
}

void MainWindow::applyPlaceFromCombo(int which) {
    if (which != 1 && which != 2) return;
    QComboBox* combo = (which == 1) ? originCombo_ : destCombo_;
    if (combo == nullptr || syncingPins_) return;

    const QString text = combo->currentText().trimmed();
    const ts::NodeId id = resolvePlace(text);
    if (id == ts::kInvalidNode) {
        log(QStringLiteral("没找到地点「%1」，请从下拉列表里选，或直接点地图选点。").arg(text));
        refreshRoutePinsCard();
        return;
    }
    const QString name = QString::fromStdString(service_.graph().node(id).name);
    if (which == 1) {
        commitSelection(id, map_->targets());
        log(QStringLiteral("起点已设为：%1").arg(name));
    } else if (map_->start() == ts::kInvalidNode) {
        ts::ArrayList<ts::NodeId> none;
        commitSelection(id, none);
        log(QStringLiteral("还没有起点，已把「%1」设为起点，请再选终点。").arg(name));
    } else {
        ts::ArrayList<ts::NodeId> targets = map_->targets();
        if (targets.empty()) {
            targets.pushBack(id);
        } else {
            targets[targets.size() - 1] = id;
            for (int i = 0; i + 1 < targets.size(); ++i) {
                if (targets[i] == id) {  // 去掉与新终点重复的前序点
                    for (int k = i; k + 1 < targets.size(); ++k) targets[k] = targets[k + 1];
                    targets.popBack();
                    break;
                }
            }
        }
        commitSelection(map_->start(), targets);
        log(QStringLiteral("终点已设为：%1").arg(name));
    }
    refreshRoutePinsCard();
}

void MainWindow::useSelectedPoiAsTarget() {
    QListWidgetItem* item = poiList_->currentItem();
    if (item == nullptr) {
        log(QStringLiteral("请先在下方地点列表中选择一项。"));
        return;
    }
    const ts::NodeId id = item->data(Qt::UserRole).toInt();
    if (map_->start() == ts::kInvalidNode) {
        ts::ArrayList<ts::NodeId> none;
        commitSelection(id, none);
        log(QStringLiteral("起点：%1")
                .arg(QString::fromStdString(service_.graph().node(id).name)));
        return;
    }
    addWaypoint(id);
}

void MainWindow::clearSelection() {
    endPick();
    history_.clear();
    hasPlanned_ = false;
    lastPlanKind_ = LastPlanKind::None;
    map_->setStart(ts::kInvalidNode);
    ts::ArrayList<ts::NodeId> empty;
    map_->setTargets(empty);
    map_->clearOverlay();
    refreshRoutePinsCard();
    if (stepsToggle_ != nullptr) stepsToggle_->setVisible(false);
    if (stepsList_ != nullptr) {
        stepsList_->clear();
        stepsList_->setVisible(false);
    }
    updateEtaCard(QStringLiteral("尚未规划路线"), QStringLiteral("-- 分钟"), QStringLiteral("-- 米"),
                  QStringLiteral("选好起点和终点后，点上方「开始单点导航」"),
                  QStringLiteral("也可以直接点下面的「热门路线」，一步出结果"));
    updateEmptyState();
    log(QStringLiteral("已清空选点。"));
}

void MainWindow::refreshQuickRoutes() {
    quickRoutes_.clear();
    if (quickLayout_ != nullptr) {
        while (QLayoutItem* item = quickLayout_->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->hide();
                w->deleteLater();
            }
            delete item;
        }
    }
    if (map_ == nullptr || service_.graph().nodeCount() < 4) {
        updateEmptyState();
        return;
    }

    const auto& pois = service_.pois();
    ts::ArrayList<int> cand;
    for (int i = 0; i < pois.size() && cand.size() < 8; ++i) {
        if (pois[i].nodeId < 0) continue;
        if (pois[i].kind == ts::NodeKind::Facility || pois[i].kind == ts::NodeKind::Intersection) continue;
        cand.pushBack(i);
    }
    if (cand.size() < 2) {
        for (int i = 0; i < pois.size() && cand.size() < 8; ++i) {
            if (pois[i].nodeId >= 0) cand.pushBack(i);
        }
    }

    for (int k = 0; k + 1 < cand.size() && quickRoutes_.size() < 3; k += 2) {
        const ts::NodeId s = pois[cand[k]].nodeId;
        const ts::NodeId t = pois[cand[k + 1]].nodeId;
        if (s == t) continue;
        const ts::Metric qm = currentMetric();
        const uint8_t qMask = (qm == ts::Metric::MultimodalTime) ? service_.allowedModes()
                                                                 : static_cast<uint8_t>(ts::kModeWalk);
        const ts::RouteResult r =
            service_.planSingle(s, t, qm, qMask, clockSeconds(), ts::RouterMode::AStarLandmark);
        if (!r.found || r.distance < 30.0) continue;

        QuickRoute q;
        q.start = s;
        q.dest = t;
        q.meters = r.distance;
        q.seconds = r.seconds;
        quickRoutes_.pushBack(q);

        if (quickLayout_ == nullptr) continue;
        const int idx = quickRoutes_.size() - 1;
        const QString metres = r.distance >= 1000.0
                                   ? QStringLiteral("%1 公里").arg(r.distance / 1000.0, 0, 'f', 1)
                                   : QStringLiteral("%1 米").arg(r.distance, 0, 'f', 0);
        const int minutes = qMax(1, static_cast<int>(r.seconds / 60.0 + 0.5));
        auto* btn = new QPushButton(quickBox_);
        btn->setProperty("role", QStringLiteral("secondary"));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(
            QStringLiteral("QPushButton { text-align:left; padding:8px 12px; font-size:12px;"
                           "font-weight:600; border-radius:9px; }"));
        btn->setText(QStringLiteral("%1. %2 → %3\n      %4 · 约 %5 分钟")
                         .arg(idx + 1)
                         .arg(QString::fromStdString(service_.graph().node(s).name))
                         .arg(QString::fromStdString(service_.graph().node(t).name))
                         .arg(metres)
                         .arg(minutes));
        btn->setToolTip(QStringLiteral("一键把这两个地点设为起终点并规划路线"));
        connect(btn, &QPushButton::clicked, this, [this, idx]() { applyQuickRoute(idx); });
        quickLayout_->addWidget(btn);
    }
    updateEmptyState();
}

void MainWindow::applyQuickRoute(int index) {
    if (index < 0 || index >= quickRoutes_.size()) return;
    const QuickRoute q = quickRoutes_[index];
    ts::ArrayList<ts::NodeId> targets;
    targets.pushBack(q.dest);
    commitSelection(q.start, targets);
    planSingleRoute();
}

void MainWindow::updateEmptyState() {
    if (quickBox_ != nullptr) {
        quickBox_->setVisible(!hasPlanned_ && !quickRoutes_.empty());
    }
}

void MainWindow::refreshStepsList(const ts::ArrayList<ts::NodeId>& path,
                                  const ts::ArrayList<uint8_t>* modes) {
    if (stepsList_ == nullptr || stepsToggle_ == nullptr) return;
    stepsList_->clear();
    if (path.size() < 2) {
        stepsToggle_->setVisible(false);
        stepsList_->setVisible(false);
        return;
    }

    const ts::DirectedGraph& g = service_.graph();
    const double clk = clockSeconds();
    const ts::TransportProfile prof = service_.profile();
    const bool hasModes = (modes != nullptr && modes->size() == path.size() - 1);

    auto primaryMode = [](uint8_t m) -> uint8_t {
        if (m & ts::kModeShuttle) return ts::kModeShuttle;
        if (m & ts::kModeBike) return ts::kModeBike;
        return ts::kModeWalk;
    };
    auto modeBadge = [](uint8_t m) -> QString {
        if (m == ts::kModeShuttle) return QStringLiteral("[电瓶车]");
        if (m == ts::kModeBike) return QStringLiteral("[自行车]");
        return QStringLiteral("[步行]");
    };
    auto trafficTag = [](double avgC) -> QString {
        if (avgC >= 0.76) return QStringLiteral("畅通");
        if (avgC >= 0.56) return QStringLiteral("缓行");
        if (avgC >= 0.38) return QStringLiteral("拥堵");
        return QStringLiteral("严重拥堵");
    };
    auto displayName = [&g](ts::NodeId id) {
        QString n = QString::fromStdString(g.node(id).name);
        if (n.isEmpty() || n.startsWith(QStringLiteral("道路节点")) ||
            n.startsWith(QStringLiteral("节点"))) {
            return QStringLiteral("沿途路口");
        }
        return n;
    };
    auto isLandmark = [&g](ts::NodeId id) {
        if (g.node(id).kind == ts::NodeKind::Intersection) return false;
        const QString n = QString::fromStdString(g.node(id).name);
        return !n.isEmpty() && !n.startsWith(QStringLiteral("道路节点")) &&
               !n.startsWith(QStringLiteral("节点"));
    };

    // 若起点直接取车或乘电瓶车，首行先提示换乘准备
    if (hasModes) {
        const uint8_t m0 = primaryMode((*modes)[0]);
        if (m0 != ts::kModeWalk) {
            const int waitSec = static_cast<int>(prof.modeSwitchPenalty + 0.5);
            const QString action = (m0 == ts::kModeShuttle)
                                       ? QStringLiteral("乘坐电瓶车（候车约 %1 秒）").arg(waitSec)
                                       : QStringLiteral("扫码取车骑行（取车约 %1 秒）").arg(waitSec);
            auto* it = new QListWidgetItem(
                QStringLiteral("⇄ 在「%1」%2").arg(displayName(path[0]), action), stepsList_);
            it->setForeground(m0 == ts::kModeShuttle ? QColor(124, 58, 237) : QColor(2, 132, 199));
        }
    }

    QString fromName = displayName(path[0]);
    uint8_t curMode = hasModes ? primaryMode((*modes)[0]) : ts::kModeWalk;
    double accDist = 0.0;
    double accSec = 0.0;
    double accCongWeight = 0.0;
    int junctions = 0;
    int row = 0;

    for (int i = 0; i + 1 < path.size(); ++i) {
        const ts::NodeId u = path[i];
        const ts::NodeId v = path[i + 1];
        const uint8_t segMode = hasModes ? primaryMode((*modes)[i]) : ts::kModeWalk;
        double len = 0.0;
        double sec = 0.0;
        double c = 0.9;
        for (int a = g.firstArc(u); a != -1; a = g.nextArc(a)) {
            if (g.arcTarget(a) == v) {
                len = g.arcLength(a);
                sec = g.arcTime(a, segMode, prof, clk);
                c = g.congestion(g.arcEdge(a), clk);
                break;
            }
        }
        if (len <= 0.0) {
            len = g.euclidean(u, v);
            sec = len / std::max(0.5, prof.walkSpeed);
        }
        accDist += len;
        accSec += sec;
        accCongWeight += c * len;

        const bool last = (i + 2 == path.size());
        const uint8_t nextMode = (!last && hasModes) ? primaryMode((*modes)[i + 1]) : segMode;
        const bool modeChangesAfter = (!last && hasModes && nextMode != segMode);

        if (!isLandmark(v) && !modeChangesAfter) {
            ++junctions;
            if (!last) continue;
        }

        const double avgC = accDist > 1e-6 ? (accCongWeight / accDist) : 0.9;
        QString line = QStringLiteral("%1. %2 %3 → %4  ·  %5 · %6 · %7")
                           .arg(++row)
                           .arg(modeBadge(curMode))
                           .arg(fromName)
                           .arg(displayName(v))
                           .arg(fmtKm(accDist))
                           .arg(fmtTime(accSec))
                           .arg(trafficTag(avgC));
        if (junctions > 0) line += QStringLiteral("（经 %1 路口）").arg(junctions);
        auto* legItem = new QListWidgetItem(line, stepsList_);
        if (curMode == ts::kModeShuttle) {
            legItem->setForeground(QColor(109, 40, 217));
        } else if (curMode == ts::kModeBike) {
            legItem->setForeground(QColor(3, 105, 161));
        }

        if (modeChangesAfter) {
            QString trans;
            QColor col(5, 150, 105);
            const int boardSec = static_cast<int>(prof.modeSwitchPenalty + 0.5);
            const int alightSec =
                static_cast<int>(qMin(12.0, prof.modeSwitchPenalty * 0.25) + 0.5);
            if (nextMode == ts::kModeShuttle) {
                trans = QStringLiteral("⇄ 在「%1」换乘电瓶车（候车约 %2 秒）")
                            .arg(displayName(v))
                            .arg(boardSec);
                col = QColor(124, 58, 237);
            } else if (nextMode == ts::kModeBike) {
                trans = QStringLiteral("⇄ 在「%1」扫码取车骑行（取车约 %2 秒）")
                            .arg(displayName(v))
                            .arg(boardSec);
                col = QColor(2, 132, 199);
            } else if (segMode == ts::kModeShuttle) {
                trans = QStringLiteral("⇄ 在「%1」下车改为步行（约 %2 秒）")
                            .arg(displayName(v))
                            .arg(alightSec);
            } else {
                trans = QStringLiteral("⇄ 在「%1」还车改为步行（约 %2 秒）")
                            .arg(displayName(v))
                            .arg(alightSec);
            }
            auto* tItem = new QListWidgetItem(trans, stepsList_);
            tItem->setForeground(col);
            curMode = nextMode;
        }

        fromName = displayName(v);
        accDist = 0.0;
        accSec = 0.0;
        accCongWeight = 0.0;
        junctions = 0;
    }

    const int rows = stepsList_->count();
    stepsList_->setFixedHeight(qMin(196, 16 + rows * 38));

    const QString base = QStringLiteral("▸ 查看分步路段（共 %1 步）").arg(rows);
    stepsToggle_->setProperty("collapsedText", base);
    stepsToggle_->setText(stepsToggle_->isChecked() ? QStringLiteral("▾ 收起分步路段") : base);
    stepsToggle_->setVisible(true);
    setStepsExpanded(stepsToggle_->isChecked());
}

void MainWindow::setStepsExpanded(bool expanded) {
    if (stepsList_ == nullptr) return;
    travel::ui::motion::setExpanded(stepsList_, expanded);
    if (stepsToggle_ != nullptr) {
        const QString base = stepsToggle_->property("collapsedText").toString();
        stepsToggle_->setText(expanded ? QStringLiteral("▾ 收起分步路段") : base);
    }
}

void MainWindow::planSingleRoute() { planSingleRouteInternal(false); }

void MainWindow::planSingleRouteInternal(bool quiet) {
    const ts::NodeId s = map_->start();
    const ts::ArrayList<ts::NodeId>& targets = map_->targets();
    if (s == ts::kInvalidNode || targets.empty()) {
        if (!quiet) {
            QMessageBox::information(this, QStringLiteral("提示"),
                                     QStringLiteral("请先在地图上选择起点和至少一个终点。"));
        }
        return;
    }
    const ts::NodeId t = targets[targets.size() - 1];
    const ts::Metric metric = currentMetric();
    const ts::RouterMode routerMode =
        static_cast<ts::RouterMode>(routerCombo_->currentData().toInt());
    const double clk = clockSeconds();
    const bool isMultimodal = (metric == ts::Metric::MultimodalTime);
    // 最短距离与实时最快采用纯步行基线，避免与混合交通混为一谈；
    // 混合交通最快走分层图 MultiModalSolver，按实际换乘代价择优组合步行 + 电瓶车/自行车。
    const uint8_t singleMask =
        isMultimodal ? service_.allowedModes() : static_cast<uint8_t>(ts::kModeWalk);
    const ts::RouteResult r =
        service_.planSingle(s, t, metric, singleMask, clk, routerMode);

    if (!r.found) {
        if (!quiet) log(QStringLiteral("未找到可行路径（可能受通行方式限制或路网不连通）。"));
        return;
    }
    map_->showSinglePath(r.path, r.modes, isMultimodal);
    hasPlanned_ = true;
    lastPlanKind_ = LastPlanKind::Single;
    updateEmptyState();
    refreshStepsList(r.path, &r.modes);

    const ts::DirectedGraph& g = service_.graph();
    const QString sName = QString::fromStdString(g.node(s).name);
    const QString tName = QString::fromStdString(g.node(t).name);
    const QString fastLabel =
        (service_.fastMode() == ts::kModeBike) ? QStringLiteral("自行车") : QStringLiteral("电瓶车");

    QString cardTitle = QStringLiteral("单点导航 · %1").arg(metricCombo_->currentText());
    QString metaLine;
    QString seqLine = QStringLiteral("路线：%1 → %2").arg(sName, tName);
    QString extraLog;

    if (isMultimodal) {
        auto primaryMode = [](uint8_t m) -> uint8_t {
            if (m & ts::kModeShuttle) return ts::kModeShuttle;
            if (m & ts::kModeBike) return ts::kModeBike;
            return ts::kModeWalk;
        };
        double walkMeters = 0.0, fastMeters = 0.0;
        int switches = 0;
        QStringList chainParts;
        int i = 0;
        while (i < r.modes.size() && i + 1 < r.path.size()) {
            const uint8_t pm = primaryMode(r.modes[i]);
            if (i == 0 && pm != ts::kModeWalk) ++switches;
            if (i > 0 && pm != primaryMode(r.modes[i - 1])) ++switches;
            double runLen = 0.0;
            while (i < r.modes.size() && i + 1 < r.path.size() && primaryMode(r.modes[i]) == pm) {
                double segLen = 0.0;
                for (int a = g.firstArc(r.path[i]); a != -1; a = g.nextArc(a)) {
                    if (g.arcTarget(a) == r.path[i + 1]) {
                        segLen = g.arcLength(a);
                        break;
                    }
                }
                if (segLen <= 0.0) segLen = g.euclidean(r.path[i], r.path[i + 1]);
                runLen += segLen;
                ++i;
            }
            if (pm == ts::kModeWalk) {
                walkMeters += runLen;
                chainParts << QStringLiteral("步行 %1").arg(fmtKm(runLen));
            } else {
                fastMeters += runLen;
                chainParts << QStringLiteral("%1 %2").arg(fastLabel, fmtKm(runLen));
            }
        }
        const ts::RouteResult walkRef =
            service_.planSingle(s, t, ts::Metric::Time, ts::kModeWalk, clk, ts::RouterMode::AStar);
        const double savedSec = walkRef.found ? (walkRef.seconds - r.seconds) : 0.0;
        if (fastMeters > 1.0) {
            const double pct =
                (walkRef.found && walkRef.seconds > 1e-6) ? (savedSec / walkRef.seconds * 100.0) : 0.0;
            metaLine = QStringLiteral("分层图最优 · 换乘 %1 次 · 比纯步行省 %2（提速 %3%）")
                           .arg(switches)
                           .arg(fmtTime(qMax(0.0, savedSec)))
                           .arg(qMax(0.0, pct), 0, 'f', 0);
            seqLine = QStringLiteral("方案：%1").arg(chainParts.join(QStringLiteral(" → ")));
            extraLog = QStringLiteral("\n  混合组成：步行 %1 + %2 %3（换乘 %4 次）"
                                      "\n  对比纯步行：%5 → %6（节省 %7）")
                           .arg(fmtKm(walkMeters))
                           .arg(fastLabel)
                           .arg(fmtKm(fastMeters))
                           .arg(switches)
                           .arg(fmtTime(walkRef.seconds))
                           .arg(fmtTime(r.seconds))
                           .arg(fmtTime(qMax(0.0, savedSec)));
        } else {
            metaLine = QStringLiteral("分层图最优 · 短途全程步行更省时（换乘耗时不划算）");
            seqLine = QStringLiteral("方案：全程步行 %1（%2 → %3）")
                          .arg(fmtKm(r.distance), sName, tName);
            extraLog = QStringLiteral("\n  混合决策：路程较短或干线拥堵，换乘成本高于收益，自动保持纯步行");
        }
        if (!quiet && stepsToggle_ != nullptr && !stepsToggle_->isChecked()) {
            stepsToggle_->setChecked(true);
        }
    } else if (metric == ts::Metric::Time) {
        const ts::RouteResult distRef =
            service_.planSingle(s, t, ts::Metric::Distance, ts::kModeWalk, clk, ts::RouterMode::AStar);
        const double savedSec = distRef.found ? (distRef.seconds - r.seconds) : 0.0;
        if (savedSec >= 3.0) {
            metaLine = QStringLiteral("%1 · 已自动避开拥堵路段 · 比最短路省 %2")
                           .arg(routerFriendlyName(routerMode), fmtTime(savedSec));
        } else {
            metaLine = QStringLiteral("%1 · 沿途 %2 个节点 · 用时 %3 μs")
                           .arg(routerFriendlyName(routerMode))
                           .arg(r.path.size())
                           .arg(r.micros, 0, 'f', 1);
        }
    } else {
        metaLine = QStringLiteral("%1 · 沿途 %2 个节点 · 用时 %3 μs")
                       .arg(routerFriendlyName(routerMode))
                       .arg(r.path.size())
                       .arg(r.micros, 0, 'f', 1);
    }

    updateEtaCard(cardTitle, fmtTime(r.seconds), fmtKm(r.distance), metaLine, seqLine);

    if (!quiet) {
        const QString algoUsed = isMultimodal ? QStringLiteral("分层图多交通 Dijkstra")
                                              : routerFriendlyName(routerMode);
        QString detail = QStringLiteral(
                             "单点导航 · %1 → %2\n"
                             "  规划依据：%3\n"
                             "  路网距离 %4，预计用时 %5\n"
                             "  算法：%6（扩展 %7 个状态，松弛 %8 次，用时 %9 μs）%10")
                             .arg(sName, tName, metricCombo_->currentText(),
                                  fmtKm(r.distance), fmtTime(r.seconds), algoUsed)
                             .arg(r.settled)
                             .arg(r.relaxed)
                             .arg(r.micros, 0, 'f', 1)
                             .arg(extraLog);
        log(detail);
    }
}

void MainWindow::planRoundTrip() { planRoundTripInternal(false); }

void MainWindow::planRoundTripInternal(bool quiet) {
    const ts::NodeId s = map_->start();
    const ts::ArrayList<ts::NodeId>& targets = map_->targets();
    if (s == ts::kInvalidNode || targets.empty()) {
        if (!quiet) {
            QMessageBox::information(this, QStringLiteral("提示"),
                                     QStringLiteral("多点回路需要起点和至少一个途经点。"));
        }
        return;
    }
    const ts::Metric metric = currentMetric();
    const ts::TspAlgorithm algo = currentTsp();
    const bool isMultimodal = (metric == ts::Metric::MultimodalTime);
    const uint8_t mask = isMultimodal ? service_.allowedModes() : static_cast<uint8_t>(ts::kModeWalk);
    const ts::RoundTripPlan plan =
        service_.planRoundTrip(s, targets, algo, metric, clockSeconds(), mask);
    if (!plan.ok) {
        if (!quiet) log(QStringLiteral("多点回路规划失败（图不连通或途经点不可达）。"));
        return;
    }
    map_->showRoundTripPath(plan.path, plan.modes, isMultimodal);
    hasPlanned_ = true;
    lastPlanKind_ = LastPlanKind::RoundTrip;
    updateEmptyState();
    refreshStepsList(plan.path, &plan.modes);

    QString order;
    for (int i = 0; i < plan.waypoints.size(); ++i) {
        if (i > 0) order += QStringLiteral(" → ");
        order += QString::fromStdString(service_.graph().node(plan.waypoints[i]).name);
    }
    updateEtaCard(
        QStringLiteral("多点回路 · %1").arg(metricCombo_->currentText()),
        fmtTime(plan.totalSeconds), fmtKm(plan.totalDistance),
        QStringLiteral("%1 · 用时 %2 μs · %3")
            .arg(tspShortName(algo))
            .arg(plan.tsp.micros, 0, 'f', 1)
            .arg(plan.tsp.optimal ? QStringLiteral("已确认最短") : QStringLiteral("近似解，不保证最短")),
        QStringLiteral("游览顺序：%1").arg(order));
    if (!quiet) {
        log(QStringLiteral(
                "多点回路 · %1\n"
                "  游览顺序：%2\n"
                "  路径评分 %3，总距离 %4，预计用时 %5\n"
                "  算法：%6\n"
                "  共试了 %7 种走法，用时 %8 μs\n"
                "  结论：%9")
                .arg(metricCombo_->currentText())
                .arg(order)
                .arg(plan.tsp.cost, 0, 'f', 1)
                .arg(fmtKm(plan.totalDistance))
                .arg(fmtTime(plan.totalSeconds))
                .arg(tspFriendlyName(algo))
                .arg(plan.tsp.explored)
                .arg(plan.tsp.micros, 0, 'f', 1)
                .arg(plan.tsp.optimal ? QStringLiteral("已确认是最短的走法")
                                      : QStringLiteral("近似解，不保证最短，但用时极短")));
    }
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
    const ts::Metric baseMetric =
        (metric == ts::Metric::MultimodalTime) ? ts::Metric::Time : metric;
    const auto cmp = service_.compareSingle(s, t, baseMetric, ts::kModeWalk, clockSeconds());
    if (!cmp.dijkstra.found || !cmp.astar.found || !cmp.astarLandmark.found) {
        log(QStringLiteral("对比失败：路径不可达。"));
        return;
    }
    const bool sameL =
        std::fabs(cmp.dijkstra.cost - cmp.astarLandmark.cost) < 1e-6;
    QString extraMm;
    if (metric == ts::Metric::MultimodalTime) {
        const ts::RouteResult mm = service_.planMultimodal(s, t, clockSeconds());
        if (mm.found) {
            extraMm = QStringLiteral(
                          "\n  分层图混合交通     ：预计用时 %1（比纯步行省 %2），扩展 %3 个状态，用时 %4 μs")
                          .arg(fmtTime(mm.seconds))
                          .arg(fmtTime(qMax(0.0, cmp.dijkstra.seconds - mm.seconds)))
                          .arg(mm.settled)
                          .arg(mm.micros, 0, 'f', 1);
        }
    }
    log(QStringLiteral(
            "三种找路算法比一比（按「%1」）\n"
            "  Dijkstra（全向搜索）：路径评分 %2，查了 %3 个路口，用时 %4 μs\n"
            "  A*（朝目标搜索）    ：路径评分 %5，查了 %6 个路口，用时 %7 μs\n"
            "  A* 地标加速         ：路径评分 %8，查了 %9 个路口，用时 %10 μs%17\n"
            "  结果：三条路%11；A* 少查 %12% 的路口，地标版少查 %13%；地标版比 A* 再快 %14 倍\n"
            "  备注：地标表建一次约 %15 μs（%16 个地标），之后所有查询共用")
            .arg(QString::fromUtf8(ts::metricName(baseMetric)))
            .arg(cmp.dijkstra.cost, 0, 'f', 1)
            .arg(cmp.dijkstra.settled)
            .arg(cmp.dijkstra.micros, 0, 'f', 1)
            .arg(cmp.astar.cost, 0, 'f', 1)
            .arg(cmp.astar.settled)
            .arg(cmp.astar.micros, 0, 'f', 1)
            .arg(cmp.astarLandmark.cost, 0, 'f', 1)
            .arg(cmp.astarLandmark.settled)
            .arg(cmp.astarLandmark.micros, 0, 'f', 1)
            .arg(sameL ? QStringLiteral("一样长（都拿到了最短路径）")
                       : QStringLiteral("不一样长（说明实现有问题）"))
            .arg(cmp.dijkstra.settled > 0
                     ? (1.0 - static_cast<double>(cmp.astar.settled) / cmp.dijkstra.settled) * 100.0
                     : 0.0,
                 0, 'f', 1)
            .arg(cmp.dijkstra.settled > 0
                     ? (1.0 - static_cast<double>(cmp.astarLandmark.settled) /
                                cmp.dijkstra.settled) *
                           100.0
                     : 0.0,
                 0, 'f', 1)
            .arg(cmp.astarLandmark.micros > 0
                     ? cmp.astar.micros / cmp.astarLandmark.micros
                     : 0.0,
                 0, 'f', 2)
            .arg(cmp.landmarkBuildMicros, 0, 'f', 0)
            .arg(service_.landmarkCount())
            .arg(extraMm));
}

void MainWindow::runDemo() {
    if (map_->layerMode() != MapLayerMode::Schematic && service_.graph().nodeCount() == 121) {
        // 等待真实地图瓦片提取完成后自动演示
        pendingDemoAfterExtract_ = true;
    }
    const auto& pois = service_.pois();
    const ts::DirectedGraph& g = service_.graph();
    ts::ArrayList<int> landmarks;
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].kind != ts::NodeKind::Facility && pois[i].kind != ts::NodeKind::Intersection &&
            pois[i].nodeId >= 0 && pois[i].nodeId < g.nodeCount()) {
            landmarks.pushBack(i);
        }
    }
    if (landmarks.size() < 2) return;

    // 挑选一对跨度适中（约 550m~1500m）且能体现「步行接驳 + 快行干线」换乘差异的真实地标组合
    int bestS = landmarks[0];
    int bestT = landmarks[1];
    double bestScore = -1e18;
    const double clk = clockSeconds();
    const int limit = qMin(landmarks.size(), 10);
    for (int i = 0; i < limit; ++i) {
        for (int j = i + 1; j < limit; ++j) {
            const ts::NodeId u = pois[landmarks[i]].nodeId;
            const ts::NodeId v = pois[landmarks[j]].nodeId;
            const double eu = g.euclidean(u, v);
            if (eu < 240.0) continue;
            const ts::RouteResult mm = service_.planMultimodal(u, v, clk);
            if (!mm.found || mm.distance < 350.0 || mm.distance > 2400.0) continue;
            bool hasWalk = false, hasFast = false;
            for (int k = 0; k < mm.modes.size(); ++k) {
                if (mm.modes[k] == ts::kModeWalk) hasWalk = true;
                if (mm.modes[k] == service_.fastMode()) hasFast = true;
            }
            double score = 0.0;
            if (hasWalk && hasFast) score += 200.0;
            else if (hasFast) score += 80.0;
            score -= std::fabs(mm.distance - 950.0) * 0.12;
            if (score > bestScore) {
                bestScore = score;
                bestS = landmarks[i];
                bestT = landmarks[j];
            }
        }
    }
    map_->setStart(pois[bestS].nodeId);
    ts::ArrayList<ts::NodeId> targets;
    targets.pushBack(pois[bestT].nodeId);
    map_->setTargets(targets);
    refreshRoutePinsCard();
    planSingleRoute();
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
            "批量测速（随机 %1 组起终点，按最短距离规划）\n"
            "  Dijkstra（全向搜索）：平均 %2 μs，平均查 %3 个路口\n"
            "  A*（朝目标搜索）    ：平均 %4 μs，平均查 %5 个路口\n"
            "  结论：A* 平均快 %6 倍")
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
