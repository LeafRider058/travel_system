// src/ui/unified_app_window.cpp
#include "unified_app_window.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include "main_window.h"
#include "member_b_main_window.h"
#include "ui/diary_main_window.h"

namespace travel::ui {

UnifiedAppWindow::UnifiedAppWindow(QWidget* parent) : QMainWindow(parent) {
    setupUi();
    switchToPage(0);
}

void UnifiedAppWindow::setupUi() {
    setWindowTitle(QStringLiteral("智游 · 个性化旅游系统 (C++17 / Qt 6)"));
    setMinimumSize(1180, 740);
    resize(1380, 840);

    auto* root = new QWidget(this);
    auto* layout = new QHBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    layout->addWidget(createSidebar());

    stack_ = new QStackedWidget(root);
    stack_->setStyleSheet(QStringLiteral("QStackedWidget { background-color: #f1f5f9; }"));

    // 0: 首页概览
    stack_->addWidget(createHomePage());

    // 1: 旅游前 · 景点推荐 / 查询 / 周边 / 多用户（嵌入成员 B）
    recommendPage_ = new MemberBMainWindow(stack_);
    recommendPage_->setWindowFlags(Qt::Widget);
    stack_->addWidget(recommendPage_);

    // 2: 旅游中 · 景区/校园智能路网导航（嵌入成员 A）
    routePage_ = new MainWindow(stack_);
    routePage_->setWindowFlags(Qt::Widget);
    stack_->addWidget(routePage_);

    // 3: 旅游后 · 旅游日记 / 压缩 / AIGC 动画（嵌入成员 C）
    diaryPage_ = new DiaryMainWindow(stack_);
    diaryPage_->setWindowFlags(Qt::Widget);
    stack_->addWidget(diaryPage_);

    // 跨模块丝滑联动：在「景点推荐与查询」点击「去地图导航」精准纠偏定位全部 459 个真实景点
    connect(recommendPage_, &MemberBMainWindow::navigateToSiteRequested, this,
            [this](const QString& siteName, const QString& region, double wgsLat, double wgsLon, bool isCampus) {
                switchToPage(2);
                if (routePage_) {
                    routePage_->focusAttraction(siteName, region, wgsLat, wgsLon, isCampus);
                }
            });

    layout->addWidget(stack_, 1);
    setCentralWidget(root);
}

QWidget* UnifiedAppWindow::createSidebar() {
    auto* sidebar = new QFrame(this);
    sidebar->setFixedWidth(228);
    sidebar->setStyleSheet(QStringLiteral(R"(
        QFrame#Sidebar {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
                                        stop:0 #0f172a, stop:1 #1e293b);
            border-right: 1px solid #334155;
        }
        QPushButton[nav="true"] {
            background: transparent;
            color: #cbd5e1;
            text-align: left;
            padding: 12px 16px;
            border-radius: 9px;
            font-size: 14px;
            font-weight: 600;
            border: 1px solid transparent;
        }
        QPushButton[nav="true"]:hover {
            background: rgba(255, 255, 255, 0.08);
            color: #ffffff;
        }
        QPushButton[nav="true"][active="true"] {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                                        stop:0 #2563eb, stop:1 #3b82f6);
            color: #ffffff;
            border: 1px solid rgba(147, 197, 253, 0.35);
        }
    )"));
    sidebar->setObjectName(QStringLiteral("Sidebar"));

    auto* vbox = new QVBoxLayout(sidebar);
    vbox->setContentsMargins(16, 22, 16, 18);
    vbox->setSpacing(8);

    // 品牌标识区
    auto* brandTitle = new QLabel(QStringLiteral("智游 · TravelAI"), sidebar);
    brandTitle->setStyleSheet(QStringLiteral("color:#ffffff; font-size:20px; font-weight:800;"));
    vbox->addWidget(brandTitle);

    auto* brandSub = new QLabel(QStringLiteral("个性化旅游规划与社区平台"), sidebar);
    brandSub->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:11px; margin-bottom:10px;"));
    vbox->addWidget(brandSub);

    auto* sep = new QFrame(sidebar);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(QStringLiteral("background-color: rgba(148, 163, 184, 0.25); max-height: 1px;"));
    vbox->addWidget(sep);
    vbox->addSpacing(8);

    auto* sectionLabel = new QLabel(QStringLiteral("功能导航"), sidebar);
    sectionLabel->setStyleSheet(QStringLiteral("color:#64748b; font-size:11px; font-weight:700; padding-left:6px;"));
    vbox->addWidget(sectionLabel);

    struct NavItem {
        QString label;
        QString tip;
    };
    const QList<NavItem> items = {
        {QStringLiteral("首页概览"), QStringLiteral("快速了解全流程功能并一键直达")},
        {QStringLiteral("景点推荐与检索"), QStringLiteral("旅游前：Top-K 动态推荐、多关键字查询、周边设施、多用户登录")},
        {QStringLiteral("智能路网导航"), QStringLiteral("旅游中：200+ 景区校园地图、动态拥挤度、混合交通、多点回路")},
        {QStringLiteral("旅游日记与 AIGC"), QStringLiteral("旅游后：日记社区、全文检索、无损压缩、AIGC 旅游动画")}
    };

    navButtons_.clear();
    for (int i = 0; i < items.size(); ++i) {
        auto* btn = new QPushButton(items[i].label, sidebar);
        btn->setProperty("nav", true);
        btn->setProperty("active", false);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(items[i].tip);
        connect(btn, &QPushButton::clicked, this, [this, i]() { switchToPage(i); });
        vbox->addWidget(btn);
        navButtons_.append(btn);
    }

    vbox->addStretch(1);

    // 底部信息卡片
    auto* infoCard = new QFrame(sidebar);
    infoCard->setObjectName(QStringLiteral("SidebarInfoCard"));
    infoCard->setStyleSheet(QStringLiteral(
        "QFrame#SidebarInfoCard { background: rgba(255, 255, 255, 0.06);"
        "border: 1px solid rgba(148, 163, 184, 0.22); border-radius: 10px; }"));
    auto* infoLayout = new QVBoxLayout(infoCard);
    infoLayout->setContentsMargins(12, 10, 12, 10);
    infoLayout->setSpacing(4);
    auto* infoTitle = new QLabel(QStringLiteral("BUPT 数据结构大作业"), infoCard);
    infoTitle->setStyleSheet(QStringLiteral("color:#e2e8f0; font-size:12px; font-weight:700; border:none; background:transparent;"));
    auto* infoDesc = new QLabel(QStringLiteral("C++17 · Qt 6 · 全自研算法\n点击左侧随时切换模块"), infoCard);
    infoDesc->setWordWrap(true);
    infoDesc->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:11px; border:none; background:transparent;"));
    infoLayout->addWidget(infoTitle);
    infoLayout->addWidget(infoDesc);
    vbox->addWidget(infoCard);

    return sidebar;
}

QWidget* UnifiedAppWindow::createMetricCard(const QString& value,
                                            const QString& title,
                                            const QString& subtitle,
                                            const QString& accentColor) {
    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("MetricCard"));
    card->setStyleSheet(QStringLiteral(
        "QFrame#MetricCard { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }"
        "QFrame#MetricCard:hover { border:1px solid #93c5fd; }"));
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(4);

    auto* valLbl = new QLabel(value, card);
    valLbl->setStyleSheet(
        QStringLiteral("font-size:24px; font-weight:800; color:%1; border:none; background:transparent;").arg(accentColor));
    auto* titleLbl = new QLabel(title, card);
    titleLbl->setStyleSheet(QStringLiteral("font-size:14px; font-weight:700; color:#0f172a; border:none; background:transparent;"));
    auto* subLbl = new QLabel(subtitle, card);
    subLbl->setStyleSheet(QStringLiteral("font-size:12px; color:#64748b; border:none; background:transparent;"));
    subLbl->setWordWrap(true);

    layout->addWidget(valLbl);
    layout->addWidget(titleLbl);
    layout->addWidget(subLbl);
    return card;
}

QWidget* UnifiedAppWindow::createJourneyCard(const QString& stepBadge,
                                             const QString& title,
                                             const QString& desc,
                                             const QString& ctaText,
                                             const QString& badgeBg,
                                             const QString& badgeFg,
                                             int targetPageIndex,
                                             bool triggerRouteDemo) {
    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("JourneyCard"));
    card->setStyleSheet(QStringLiteral(
        "QFrame#JourneyCard { background:#ffffff; border:1px solid #e2e8f0; border-radius:14px; }"
        "QFrame#JourneyCard:hover { border:1px solid #93c5fd; }"));
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(22, 20, 22, 20);
    layout->setSpacing(10);

    auto* badge = new QLabel(stepBadge, card);
    badge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    badge->setStyleSheet(
        QStringLiteral("background:%1; color:%2; padding:4px 12px; border-radius:10px;"
                       "font-size:11px; font-weight:700; border:none;")
            .arg(badgeBg, badgeFg));
    layout->addWidget(badge);

    auto* titleLbl = new QLabel(title, card);
    titleLbl->setStyleSheet(QStringLiteral("font-size:17px; font-weight:800; color:#0f172a; border:none; background:transparent;"));
    layout->addWidget(titleLbl);

    auto* descLbl = new QLabel(desc, card);
    descLbl->setWordWrap(true);
    descLbl->setStyleSheet(QStringLiteral("font-size:13px; color:#475569; border:none; background:transparent;"));
    layout->addWidget(descLbl, 1);

    auto* btn = new QPushButton(ctaText, card);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setMinimumHeight(38);
    connect(btn, &QPushButton::clicked, this, [this, targetPageIndex, triggerRouteDemo]() {
        switchToPage(targetPageIndex);
        if (triggerRouteDemo && routePage_) {
            QTimer::singleShot(120, routePage_, &MainWindow::runDemo);
        }
    });
    layout->addWidget(btn);
    return card;
}

QWidget* UnifiedAppWindow::createHomePage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* container = new QWidget();
    auto* root = new QVBoxLayout(container);
    root->setContentsMargins(28, 24, 28, 24);
    root->setSpacing(20);

    // Hero 横幅
    auto* hero = new QFrame(container);
    hero->setObjectName(QStringLiteral("HeroCard"));
    hero->setStyleSheet(QStringLiteral(R"(
        QFrame#HeroCard {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
                                        stop:0 #1e3a8a, stop:0.55 #2563eb, stop:1 #0284c7);
            border-radius: 16px;
            border: none;
        }
    )"));
    auto* heroLayout = new QVBoxLayout(hero);
    heroLayout->setContentsMargins(30, 28, 30, 28);
    heroLayout->setSpacing(10);

    auto* heroTag = new QLabel(QStringLiteral("全流程智能出行助手 · 一站式体验"), hero);
    heroTag->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    heroTag->setStyleSheet(QStringLiteral(
        "background: rgba(255,255,255,0.18); color:#e0f2fe; padding:4px 12px;"
        "border-radius:11px; font-size:12px; font-weight:600; border:none;"));
    heroLayout->addWidget(heroTag);

    auto* heroTitle = new QLabel(QStringLiteral("开启你的下一段个性化旅程"), hero);
    heroTitle->setStyleSheet(QStringLiteral("color:#ffffff; font-size:28px; font-weight:800; border:none; background:transparent;"));
    heroLayout->addWidget(heroTitle);

    auto* heroSub = new QLabel(
        QStringLiteral("覆盖「旅游前选地推荐 → 旅游中内部智能导航与周边查找 → 旅游后日记记录与 AIGC 动画」完整闭环，"
                       "全部核心查询、排序、最短路与压缩算法均由 C++17 自研并支持实时性能对比。"),
        hero);
    heroSub->setWordWrap(true);
    heroSub->setStyleSheet(QStringLiteral("color:#dbeafe; font-size:14px; border:none; background:transparent;"));
    heroLayout->addWidget(heroSub);

    auto* heroBtns = new QHBoxLayout();
    heroBtns->setSpacing(12);
    auto* startRecBtn = new QPushButton(QStringLiteral("立即发现热门景点"), hero);
    startRecBtn->setCursor(Qt::PointingHandCursor);
    startRecBtn->setMinimumHeight(40);
    startRecBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#ffffff; color:#1d4ed8; border-radius:8px; padding:0 20px; font-weight:700; }"
        "QPushButton:hover { background:#eff6ff; }"));
    connect(startRecBtn, &QPushButton::clicked, this, [this]() { switchToPage(1); });

    auto* startDemoBtn = new QPushButton(QStringLiteral("一键演示智能路网导航"), hero);
    startDemoBtn->setCursor(Qt::PointingHandCursor);
    startDemoBtn->setMinimumHeight(40);
    startDemoBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.18); color:#ffffff; border:1px solid rgba(255,255,255,0.45);"
        "border-radius:8px; padding:0 20px; font-weight:700; }"
        "QPushButton:hover { background:rgba(255,255,255,0.28); }"));
    connect(startDemoBtn, &QPushButton::clicked, this, [this]() {
        switchToPage(2);
        if (routePage_) {
            QTimer::singleShot(120, routePage_, &MainWindow::runDemo);
        }
    });

    heroBtns->addWidget(startRecBtn);
    heroBtns->addWidget(startDemoBtn);
    heroBtns->addStretch(1);
    heroLayout->addSpacing(4);
    heroLayout->addLayout(heroBtns);
    root->addWidget(hero);

    // 数据概览卡片行
    auto* metricsRow = new QHBoxLayout();
    metricsRow->setSpacing(14);
    metricsRow->addWidget(createMetricCard(QStringLiteral("459+"),
                                           QStringLiteral("真实景点目录"),
                                           QStringLiteral("支持最小堆 Top-K 推荐与多关键字联合检索"),
                                           QStringLiteral("#2563eb")));
    metricsRow->addWidget(createMetricCard(QStringLiteral("200+"),
                                           QStringLiteral("景区与校园路网"),
                                           QStringLiteral("含动态拥挤度、步行/自行车/电瓶车混合寻路"),
                                           QStringLiteral("#059669")));
    metricsRow->addWidget(createMetricCard(QStringLiteral("2 种"),
                                           QStringLiteral("自研无损压缩"),
                                           QStringLiteral("Huffman 与 LZ77 持久化存储 + AIGC 动画"),
                                           QStringLiteral("#7c3aed")));
    metricsRow->addWidget(createMetricCard(QStringLiteral("O(1) / O(log K)"),
                                           QStringLiteral("零 O(n) 退化"),
                                           QStringLiteral("所有核心模块内置多算法实测耗时对比"),
                                           QStringLiteral("#d97706")));
    root->addLayout(metricsRow);

    // 三阶段旅程引导卡片
    auto* secTitle = new QLabel(QStringLiteral("三步畅游 · 选择你当前想体验的功能"), container);
    secTitle->setStyleSheet(QStringLiteral("font-size:17px; font-weight:800; color:#0f172a; margin-top:4px;"));
    root->addWidget(secTitle);

    auto* cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(16);
    cardsRow->addWidget(createJourneyCard(
        QStringLiteral("STEP 1 · 旅游前"),
        QStringLiteral("景点推荐与周边查询"),
        QStringLiteral("按热度、评分与个人兴趣标签智能推荐 Top-K 目的地；"
                       "支持前缀自动补全与多关键字筛选，进入景区后还能按真实路网距离查找附近洗手间、餐厅与超市。"),
        QStringLiteral("进入推荐与查询 →"),
        QStringLiteral("#dbeafe"), QStringLiteral("#1d4ed8"), 1));

    cardsRow->addWidget(createJourneyCard(
        QStringLiteral("STEP 2 · 旅游中"),
        QStringLiteral("矢量地图与智能导航"),
        QStringLiteral("在交互式矢量地图上点击起点与多个途经点，自由拖动时间轴观察实时拥挤度变化；"
                       "一键规划最短距离、混合交通最短时间或游览多点后返回起点的最优回路。"),
        QStringLiteral("进入路网导航并演示 →"),
        QStringLiteral("#d1fae5"), QStringLiteral("#047857"), 2, true));

    cardsRow->addWidget(createJourneyCard(
        QStringLiteral("STEP 3 · 旅游后"),
        QStringLiteral("旅游日记与 AIGC 动画"),
        QStringLiteral("撰写并无损压缩保存图文/视频游记，体验哈希表与跳表精确查、倒排索引与 KMP 全文检索；"
                       "选中任意日记即可一键生成分镜并流畅播放专属旅游纪念动画。"),
        QStringLiteral("进入日记与 AIGC →"),
        QStringLiteral("#ede9fe"), QStringLiteral("#6d28d9"), 3));
    root->addLayout(cardsRow);

    root->addStretch(1);
    scroll->setWidget(container);
    return scroll;
}

void UnifiedAppWindow::switchToPage(int index) {
    if (!stack_ || index < 0 || index >= stack_->count()) return;
    stack_->setCurrentIndex(index);
    updateNavSelection(index);
}

void UnifiedAppWindow::updateNavSelection(int index) {
    for (int i = 0; i < navButtons_.size(); ++i) {
        navButtons_[i]->setProperty("active", i == index);
        navButtons_[i]->style()->unpolish(navButtons_[i]);
        navButtons_[i]->style()->polish(navButtons_[i]);
    }
}

}  // namespace travel::ui
