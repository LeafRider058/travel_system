// src/ui/unified_app_window.cpp
#include "unified_app_window.h"

#include "common/startup_trace.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QShortcut>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include "admin_console_page.h"
#include "ai_chat_widget.h"
#include "community_hub_page.h"
#include "app_icons.h"
#include "app_theme.h"
#include "main_window.h"
#include "member_b_main_window.h"
#include "motion.h"
#include "personal_center_page.h"
#include "services/user_service.h"
#include "ui/diary_main_window.h"
#include "auth_page.h"
#include "user_session.h"

namespace travel::ui {

UnifiedAppWindow::UnifiedAppWindow(QWidget* parent) : QMainWindow(parent) {
    setupUi();
    if (adminModeActive_) {
        setAdminWorkspaceMode(true);
    } else {
        switchToPage(0);
    }
    // switchToPage 会把顶层切到主界面（页面切换意味着"已经在应用里"），
    // 但启动时若仍未登录，必须把独立登录页重新压回最前，否则启动门形同虚设。
    if (rootStack_ != nullptr && (session_ == nullptr || !session_->isLoggedIn())) {
        rootStack_->setCurrentIndex(0);
        if (authPage_ != nullptr) authPage_->focusLogin();
    }
    setupNavigationShortcuts();
}

void UnifiedAppWindow::setupNavigationShortcuts() {
    // 全局快捷键会在登录门上也吃到按键，所以先判断「有没有越过启动门」：
    // 还停在登录页时只把焦点还给表单，不能让 Ctrl+1 把主界面顶出来。
    auto gateClosed = [this]() {
        return rootStack_ != nullptr && rootStack_->currentIndex() != 1;
    };

    for (int i = 0; i < kPageCount; ++i) {
        auto* shortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+%1").arg(i + 1)), this);
        connect(shortcut, &QShortcut::activated, this, [this, gateClosed, i]() {
            if (gateClosed()) {
                if (authPage_ != nullptr) authPage_->focusLogin();
                return;
            }
            if (i == 7 && (session_ == nullptr || !session_->isAdmin())) return;
            switchToPage(i);
        });
    }

    // 注意两件事：
    //   ① 不能写 QKeySequence("Ctrl+,")：逗号在 QKeySequence 文本格式里是「多个快捷键」
    //     的分隔符，"Ctrl+," 会被解析成空序列，快捷键静默失效 → 用虚拟键码组合；
    //   ② 中文输入法常把 Ctrl+, 抢去切标点，所以额外挂一个 Ctrl+P 作为退路。
    const QList<QKeySequence> settingsKeys{QKeySequence(Qt::CTRL | Qt::Key_Comma),
                                           QKeySequence(Qt::CTRL | Qt::Key_P)};
    for (const auto& seq : settingsKeys) {
        auto* settingsShortcut = new QShortcut(seq, this);
        connect(settingsShortcut, &QShortcut::activated, this, [this, gateClosed]() {
            if (gateClosed()) {
                if (authPage_ != nullptr) authPage_->focusLogin();
                return;
            }
            showSettingsPage();
        });
    }
}

void UnifiedAppWindow::setupUi() {
    setWindowTitle(QStringLiteral("智游 · 个性化旅游系统 (C++17 / Qt 6)"));
    setMinimumSize(1180, 740);
    resize(1380, 850);

    auto* root = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // 顶层堆栈：0 = 独立登录页（启动门），1 = 主界面。
    // 登录页与主界面同级，未登录时整屏只有登录表单，不再让登录卡挤在账号页里。
    rootStack_ = new QStackedWidget(root);
    rootLayout->addWidget(rootStack_);

    auto* body = new QWidget(rootStack_);
    auto* layout = new QHBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    ts::startupMark("setupUi: 骨架布局就绪");
    layout->addWidget(createSidebar());
    ts::startupMark("setupUi: 侧栏就绪");

    // 右侧主内容区：上方为管理员预览用户端时的专属返回条（普通用户完全不可见），下方为页面堆栈
    auto* rightHost = new QWidget(body);
    auto* rightLayout = new QVBoxLayout(rightHost);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);

    adminPreviewBanner_ = new QFrame(rightHost);
    adminPreviewBanner_->setObjectName(QStringLiteral("AdminPreviewBanner"));
    adminPreviewBanner_->setStyleSheet(QStringLiteral(
        "QFrame#AdminPreviewBanner { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
        "stop:0 #4C1D95, stop:1 #6D28D9); border-bottom: 1px solid #7C3AED; }"));
    adminPreviewBanner_->setFixedHeight(40);
    adminPreviewBanner_->setVisible(false);
    auto* bannerRow = new QHBoxLayout(adminPreviewBanner_);
    bannerRow->setContentsMargins(18, 0, 18, 0);
    bannerRow->setSpacing(10);
    adminPreviewLabel_ = new QLabel(
        QStringLiteral("🛡 当前正以管理员身份预览用户端视图（前台改动将实时同步）"), adminPreviewBanner_);
    adminPreviewLabel_->setStyleSheet(QStringLiteral(
        "color:#F5F3FF; font-size:12.5px; font-weight:700; background:transparent; border:none;"));
    auto* backAdminBtn = new QPushButton(QStringLiteral("🛡 返回管理员控制台 →"), adminPreviewBanner_);
    backAdminBtn->setCursor(Qt::PointingHandCursor);
    backAdminBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#FFFFFF; color:#5B21B6; border:none; border-radius:7px;"
        "padding:4px 12px; font-size:12px; font-weight:800; }"
        "QPushButton:hover { background:#EDE9FE; }"));
    connect(backAdminBtn, &QPushButton::clicked, this, [this]() { setAdminWorkspaceMode(true); });
    bannerRow->addWidget(adminPreviewLabel_);
    bannerRow->addStretch(1);
    bannerRow->addWidget(backAdminBtn);
    rightLayout->addWidget(adminPreviewBanner_);

    stack_ = new QStackedWidget(rightHost);
    stack_->setStyleSheet(QStringLiteral("QStackedWidget { background-color: %1; }")
                              .arg(QString::fromUtf8(bg::kCanvas)));
    rightLayout->addWidget(stack_, 1);

    // 页面按需创建：启动只建用户一定能看到的两页
    // （首页概览 + 提供 UserSession 的推荐页），其余页等切过去再补建。
    createPage(0);
    createPage(1);
    ts::startupMark("setupUi: 首屏页面就绪");

    // 身份中枢来自推荐页：启动门、侧栏账号卡、个人中心都向它取状态，先拿到手
    session_ = (recommendPage_ != nullptr) ? recommendPage_->userSession() : nullptr;

    if (session_ != nullptr) {
        // 账号变化刷新侧栏账号卡与工作区隔离；改头像走 profileChanged（不动账号表）
        connect(session_, &UserSession::currentUserChanged, this,
                [this](int) { refreshAccountCard(); });
        connect(session_, &UserSession::usersChanged, this, [this]() { refreshAccountCard(); });
        connect(session_, &UserSession::profileChanged, this, [this]() { refreshAccountCard(); });
    }

    // 独立登录页：用户登录 / 注册账号 / 管理员入口三分流
    authPage_ = new AuthPage(session_, rootStack_);
    authPage_->setSkipText(QStringLiteral("先逛逛（游客身份）"));
    connect(authPage_, &AuthPage::authenticated, this, [this]() {
        setAdminWorkspaceMode(false);
        switchToPage(0);
        refreshAccountCard();
        enterApp();
    });
    connect(authPage_, &AuthPage::adminAuthenticated, this, [this]() {
        setAdminWorkspaceMode(true);
        refreshAccountCard();
        enterApp();
    });
    connect(authPage_, &AuthPage::skipRequested, this, [this]() {
        setAdminWorkspaceMode(false);
        enterApp();
    });

    layout->addWidget(rightHost, 1);

    // 顺序决定索引：0 = 登录页，1 = 主界面
    rootStack_->addWidget(authPage_);
    rootStack_->addWidget(body);

    setCentralWidget(root);
    if (session_ != nullptr && session_->isLoggedIn() && session_->isAdmin()) {
        setAdminWorkspaceMode(true);
    }
    refreshAccountCard();

    // 启动门：真正未登录时先看到登录页（--login 会在 main 里把界面切进主区）
    rootStack_->setCurrentIndex(session_ != nullptr && session_->isLoggedIn() ? 1 : 0);

    // 首屏稳一下再预热剩下四页（导航 / 日记 / 对话 / 个人中心）。
    // 600ms 是留给首帧绘制与用户首次交互的窗口，之后逐页补建、
    // 每页之间让出事件循环，最终用户的感受是「点哪页都是秒开」。
    QTimer::singleShot(600, this, [this]() {
        // 预热不在启动路径上（首屏早就画完了），所以单独记一段，
        // 否则它的耗时会混进启动报告里，让「启动 800ms」这个数字失真。
        ts::startupMark("预热开始（首屏已稳定）");
        warmUpLazyPages(2);
    });
}

// ---------------------------------------------------------------------------
// 页面按需创建
// ---------------------------------------------------------------------------
QWidget* UnifiedAppWindow::pageWidget(int index) const {
    switch (index) {
        case 0: return homePage_;
        case 1: return recommendPage_;
        case 2: return routePage_;
        case 3: return diaryPage_;
        case 4: return aiChatPage_;
        case 5: return personalPage_;
        case 6: return communityPage_;
        case 7: return adminPage_;
        default: return nullptr;
    }
}

bool UnifiedAppWindow::anyPageCreating() const {
    for (int i = 0; i < kPageCount; ++i) {
        if (pageCreating_[i]) return true;
    }
    return false;
}

void UnifiedAppWindow::createPage(int index) {
    if (stack_ == nullptr || index < 0 || index >= kPageCount) return;
    if (pageWidget(index) != nullptr || pageCreating_[index]) return;

    struct Guard {
        bool& flag;
        explicit Guard(bool& f) : flag(f) { flag = true; }
        ~Guard() { flag = false; }
    } guard(pageCreating_[index]);

    switch (index) {
        case 0:
            if (homePage_ == nullptr) {
                homePage_ = createHomePage();
                stack_->addWidget(homePage_);
            }
            break;

        case 1:
            if (recommendPage_ == nullptr) {
                recommendPage_ = new MemberBMainWindow(stack_);
                recommendPage_->setWindowFlags(Qt::Widget);
                stack_->addWidget(recommendPage_);
                recommendPage_->setAuthLauncher([this]() { showAuthPage(); });
                // 「去地图导航」→ 精准定位（switchToPage(2) 会先把导航页建出来）
                connect(recommendPage_, &MemberBMainWindow::navigateToSiteRequested, this,
                        [this](const QString& siteName, const QString& region, double wgsLat,
                               double wgsLon, bool isCampus) {
                            switchToPage(2);
                            if (routePage_ != nullptr) {
                                routePage_->focusAttraction(siteName, region, wgsLat, wgsLon,
                                                            isCampus);
                            }
                        });
            }
            break;

        case 2:
            if (routePage_ == nullptr) {
                routePage_ = new MainWindow(stack_);
                routePage_->setWindowFlags(Qt::Widget);
                stack_->addWidget(routePage_);
            }
            break;

        case 3:
            if (diaryPage_ == nullptr) {
                diaryPage_ = new DiaryMainWindow(stack_);
                diaryPage_->setWindowFlags(Qt::Widget);
                if (session_ != nullptr) {
                    diaryPage_->setUserSession(session_);
                }
                stack_->addWidget(diaryPage_);
            }
            break;

        case 4:
            if (aiChatPage_ == nullptr) {
                aiChatPage_ = new AiChatWidget(stack_);
                stack_->addWidget(aiChatPage_);
                // AI 回复里的景点胶囊 → 高德实景精准定位
                connect(aiChatPage_, &AiChatWidget::navigateToSpotRequested, this,
                        [this](const QString& name, const QString& city, double wgsLat,
                               double wgsLon, bool isCampus) {
                            switchToPage(2);
                            if (routePage_ != nullptr) {
                                routePage_->focusAttraction(name, city, wgsLat, wgsLon, isCampus);
                            }
                        });
                // 可执行行程 Agent → 一键投射至实景地图并同步约束
                connect(aiChatPage_, &AiChatWidget::applyAgentPlanRequested, this,
                        [this](const travel::ui::AgentMapProjection& plan) {
                            switchToPage(2);
                            if (routePage_ == nullptr) return;
                            ts::ArrayList<ts::NodeId> waypoints;
                            for (int nid : plan.waypointNodes) waypoints.pushBack(nid);
                            ts::ArrayList<ts::NodeId> fullPath;
                            for (int nid : plan.fullPath) fullPath.pushBack(nid);
                            ts::ArrayList<uint8_t> fullModes;
                            for (uint8_t m : plan.fullModes) fullModes.pushBack(m);
                            routePage_->applyAgentPlan(
                                plan.constraints, plan.siteIndex, plan.departHour,
                                plan.metricIndex, plan.startNode, waypoints, fullPath,
                                fullModes, plan.totalDistance, plan.totalTravelSeconds,
                                plan.summaryTitle, plan.summaryMeta, plan.stopSequenceText);
                        });
                // 保存 API 配置后同步给 AIGC 动画模块
                connect(aiChatPage_, &AiChatWidget::apiConfigSaved, this, [this]() {
                    if (diaryPage_ != nullptr) {
                        diaryPage_->syncAigcConfigFromSaved();
                    }
                });
            }
            break;

        case 5:
            if (personalPage_ == nullptr) {
                personalPage_ = new PersonalCenterPage(session_, stack_);
                if (recommendPage_ != nullptr) {
                    personalPage_->setCatalog(recommendPage_->catalogPtr());
                }
                personalPage_->setLocalDiaryHandlers(
                    [this](int uid, const QString& name) {
                        QVector<travel::net::AdminUserDiaryItem> out;
                        ensurePage(3);
                        if (diaryPage_ == nullptr) return out;
                        for (const auto& d : diaryPage_->listLocalDiariesByAuthor(uid, name)) {
                            travel::net::AdminUserDiaryItem item;
                            item.id = d.id;
                            item.title = QString::fromStdString(d.title);
                            item.destination = QString::fromStdString(d.destination);
                            item.views = d.views;
                            item.avgRating = d.averageRating();
                            item.createdAt = d.createdAt;
                            out.append(item);
                        }
                        return out;
                    },
                    [this](int diaryId, int uid, const QString& name) {
                        ensurePage(3);
                        if (diaryPage_ == nullptr) return false;
                        return diaryPage_->deleteLocalDiaryByAuthor(diaryId, uid, name);
                    });
                stack_->addWidget(personalPage_);
                connect(personalPage_, &PersonalCenterPage::loginRequested, this,
                        [this]() { showAuthPage(); });
                connect(personalPage_, &PersonalCenterPage::openSpotRequested, this,
                        [this](const QString& name) {
                            switchToPage(1);
                            if (recommendPage_ != nullptr) recommendPage_->focusSpotByName(name);
                        });
                connect(personalPage_, &PersonalCenterPage::openDiaryRequested, this,
                        [this](int diaryId) {
                            switchToPage(3);
                            if (diaryPage_ != nullptr) diaryPage_->focusDiaryById(diaryId);
                        });
                connect(personalPage_, &PersonalCenterPage::diariesChanged, this, [this]() {
                    if (diaryPage_ != nullptr) diaryPage_->reloadDiaries();
                });
            }
            break;

        case 6:
            if (communityPage_ == nullptr) {
                communityPage_ = new CommunityHubPage(session_, stack_);
                stack_->addWidget(communityPage_);
                connect(communityPage_, &CommunityHubPage::loginRequested, this,
                        [this]() { showAuthPage(); });
            }
            break;

        case 7:
            if (adminPage_ == nullptr) {
                adminPage_ = new AdminConsolePage(session_, stack_);
                if (recommendPage_ != nullptr) {
                    adminPage_->setCatalog(recommendPage_->catalogPtr());
                }
                stack_->addWidget(adminPage_);
                connect(adminPage_, &AdminConsolePage::loginRequested, this,
                        [this]() { showAuthPage(); });
                connect(adminPage_, &AdminConsolePage::diariesChanged, this, [this]() {
                    if (diaryPage_ != nullptr) diaryPage_->reloadDiaries();
                    if (personalPage_ != nullptr) personalPage_->refresh();
                });
                connect(adminPage_, &AdminConsolePage::usersChanged, this, [this]() {
                    if (communityPage_ != nullptr) communityPage_->refreshAll();
                });
                connect(adminPage_, &AdminConsolePage::subTabChanged, this,
                        [this](int idx) { updateAdminNavSelection(idx); });
            }
            break;

        default:
            break;
    }
}

void UnifiedAppWindow::warmUpLazyPages(int next) {
    // 与 createPage() 的索引严格对应，计时报告里不用再回头查表
    static const char* const kPageNames[] = {"首页概览", "景点推荐", "地图导航", "旅游日记",
                                             "AI 对话", "个人中心", "旅友广场", "管理后台"};
    static_assert(sizeof(kPageNames) / sizeof(kPageNames[0]) == 8,
                  "页面名表必须和 kPageCount 保持一致");

    if (next >= kPageCount) {
        ts::startupMark("预热完成（八页全部就绪）");
        // 预热期间若用户没动过界面，这段报告就能确认「每页各花多少毫秒」；
        // 设 TRAVEL_TRACE_STARTUP=1 时才会打印，正常运行零开销。
        ts::StartupTrace::instance().dumpStage("warm-up");
        return;
    }
    // 若某个页面正在构造中（例如 DiaryMainWindow 构造期间联网触发了嵌套 QEventLoop），
    // 绝不并发重入 createPage，延后片刻再继续预热，彻底杜绝重复创建与页序错位。
    if (anyPageCreating()) {
        QTimer::singleShot(120, this, [this, next]() { warmUpLazyPages(next); });
        return;
    }
    ensurePage(next);
    // next 页及其之前若已存在，ensurePage 是幂等的（各分支都有空指针守卫）
    ts::startupMark(std::string("预热：") + kPageNames[next] + " 就绪");

    // 每建完一页让出一次事件循环，界面在预热期间保持可响应
    QTimer::singleShot(0, this, [this, next]() { warmUpLazyPages(next + 1); });
}

QWidget* UnifiedAppWindow::ensurePage(int index) {
    if (stack_ == nullptr || index < 0 || index >= kPageCount) return nullptr;
    createPage(index);
    return pageWidget(index);
}

QWidget* UnifiedAppWindow::createSidebar() {
    // 侧栏用自绘底板：深海渐变 + 顶部极光 + 点阵，比一整块 #111c33 纯色耐看得多
    auto* sidebar = new GradientPanel(GradientPanel::Surface::Sidebar, this);
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(236);
    sidebar->setStyleSheet(QStringLiteral(R"(
        QPushButton[nav="true"] {
            background: transparent;
            color: #AFC0D6;
            text-align: left;
            padding: 9px 12px 9px 14px;
            border-radius: 10px;
            font-size: 13.5px;
            font-weight: 600;
            border: none;
            border-left: 3px solid transparent;
        }
        QPushButton[nav="true"]:hover {
            background: rgba(255, 255, 255, 0.07);
            color: #FFFFFF;
        }
        QPushButton[nav="true"][active="true"] {
            background: transparent;
            color: #FFFFFF;
            font-weight: 700;
        }
    )"));

    auto* vbox = new QVBoxLayout(sidebar);
    vbox->setContentsMargins(0, 0, 0, 0);
    vbox->setSpacing(0);

    // 导航区可滚动：1366×768 这类小屏上窗口高度会被系统压缩，
    // 固定高度控件会被布局挤扁（账号卡只剩一条），滚动区能兜住这种情况
    auto* scroll = new QScrollArea(sidebar);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; border: none; }"
        "QScrollArea > QWidget > QWidget { background: transparent; }"
        "QScrollBar:vertical { background: transparent; width: 6px; margin: 2px; }"
        "QScrollBar::handle:vertical { background: rgba(148,163,184,0.45);"
        "border-radius: 3px; min-height: 28px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"));

    auto* navHost = new QWidget(scroll);
    navHost->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* vbox2 = new QVBoxLayout(navHost);
    vbox2->setContentsMargins(15, 14, 15, 8);
    vbox2->setSpacing(5);

    // 品牌 Logo + 名称锁屏区
    auto* brandRow = new QHBoxLayout();
    brandRow->setSpacing(10);
    auto* logoLbl = new QLabel(navHost);
    logoLbl->setPixmap(makeBrandLogoPixmap(38));
    logoLbl->setFixedSize(38, 38);
    brandRow->addWidget(logoLbl);

    auto* brandTextCol = new QVBoxLayout();
    brandTextCol->setSpacing(1);
    brandTitleLbl_ = new QLabel(QStringLiteral("智游 · TravelAI"), navHost);
    brandTitleLbl_->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:18px; font-weight:800;"
                                                 "background:transparent;"));
    brandSubLbl_ = new QLabel(QStringLiteral("用户端 · 智能出行平台"), navHost);
    brandSubLbl_->setStyleSheet(QStringLiteral("color:#7E93AE; font-size:11px; background:transparent;"));
    brandTextCol->addWidget(brandTitleLbl_);
    brandTextCol->addWidget(brandSubLbl_);
    brandRow->addLayout(brandTextCol);
    brandRow->addStretch();
    vbox2->addLayout(brandRow);

    vbox2->addSpacing(6);
    auto* sep = new QFrame(navHost);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(QStringLiteral("background-color: rgba(255, 255, 255, 0.08); max-height: 1px;"
                                      "border: none;"));
    vbox2->addWidget(sep);
    vbox2->addSpacing(6);

    // 侧栏导航双堆栈：0 = 纯净用户端菜单，1 = 独立管理员端菜单（双端彻底隔离，互不混杂）
    sidebarNavStack_ = new QStackedWidget(navHost);
    sidebarNavStack_->setStyleSheet(QStringLiteral("QStackedWidget { background: transparent; }"));

    // ---- Deck 0：纯净用户端导航 ----
    auto* userNavPane = new QWidget(sidebarNavStack_);
    userNavPane->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* userNavCol = new QVBoxLayout(userNavPane);
    userNavCol->setContentsMargins(0, 0, 0, 0);
    userNavCol->setSpacing(5);

    auto* userSectionLabel = new QLabel(QStringLiteral("用户端 · 核心功能"), userNavPane);
    userSectionLabel->setStyleSheet(QStringLiteral("color:#677C99; font-size:10.5px; font-weight:700;"
                                                   "padding-left: 6px; background: transparent;"));
    userNavCol->addWidget(userSectionLabel);

    struct NavItem {
        QString label;
        QString tip;
        NavIconKind icon;
    };
    const QList<NavItem> userItems = {
        {QStringLiteral("  首页概览"), QStringLiteral("快速了解全流程功能并一键直达热门实景景点"), NavIconKind::Home},
        {QStringLiteral("  景点推荐与检索"), QStringLiteral("旅游前：459 景点 Top-K 推荐、多关键字查询、周边设施"), NavIconKind::Discover},
        {QStringLiteral("  实景地图与导航"), QStringLiteral("旅游中：高德平面/卫星实景、GCJ-02 精准定位与智能寻路"), NavIconKind::RouteMap},
        {QStringLiteral("  旅游日记与 AIGC"), QStringLiteral("旅游后：真实游记与评价社区、无损压缩、大模型 AI 动画"), NavIconKind::DiaryAi},
        {QStringLiteral("  AI 智游对话"), QStringLiteral("兼容 Gemini / Claude / GPT / DeepSeek / 通义千问 / 豆包 / Kimi / 智谱 / 混元 / 文心 / 本地 Ollama"), NavIconKind::AiChat},
        {QStringLiteral("  个人中心"), QStringLiteral("账号资料、兴趣画像、收藏足迹与本机设置"), NavIconKind::User},
        {QStringLiteral("  旅友广场"), QStringLiteral("全平台真实用户互通：浏览旅友主页、互相关注、站内私信与多机服务器切换"), NavIconKind::Community}
    };

    navButtons_.clear();
    for (int i = 0; i < userItems.size(); ++i) {
        auto* btn = new QPushButton(userItems[i].label, userNavPane);
        btn->setIcon(makeNavIcon(userItems[i].icon));
        btn->setIconSize(QSize(20, 20));
        btn->setProperty("nav", true);
        btn->setProperty("active", false);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(40);
        btn->setToolTip(userItems[i].tip);
        connect(btn, &QPushButton::clicked, this, [this, i]() { switchToPage(i); });
        userNavCol->addWidget(btn);
        navButtons_.append(btn);
    }
    userNavCol->addStretch(1);

    // 选中高亮是一块独立的底板，切页时 260ms 滑到目标按钮下方
    navIndicator_ = new motion::SlidingIndicator(userNavPane);
    {
        QList<QWidget*> targets;
        for (QPushButton* b : navButtons_) targets.append(b);
        navIndicator_->setTargets(targets);
    }

    // ---- Deck 1：专属管理员端导航 ----
    auto* adminNavPane = new QWidget(sidebarNavStack_);
    adminNavPane->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* adminNavCol = new QVBoxLayout(adminNavPane);
    adminNavCol->setContentsMargins(0, 0, 0, 0);
    adminNavCol->setSpacing(6);

    auto* adminModeBadge = new QLabel(QStringLiteral("🛡 管理员工作台 · ADMIN"), adminNavPane);
    adminModeBadge->setStyleSheet(QStringLiteral(
        "background:rgba(124,58,237,0.28); color:#DDD6FE; border:1px solid rgba(167,139,250,0.45);"
        "border-radius:8px; padding:6px 10px; font-size:11.5px; font-weight:800;"));
    adminNavCol->addWidget(adminModeBadge);
    adminNavCol->addSpacing(4);

    auto* adminSec = new QLabel(QStringLiteral("全站治理模块"), adminNavPane);
    adminSec->setStyleSheet(QStringLiteral("color:#8B9EC0; font-size:10.5px; font-weight:700;"
                                           "padding-left:6px; background:transparent;"));
    adminNavCol->addWidget(adminSec);

    const QStringList adminTabTitles = {
        QStringLiteral("  👥 用户数据与封禁"),
        QStringLiteral("  📝 游记内容管理"),
        QStringLiteral("  💬 评论审核与删除"),
        QStringLiteral("  🚫 评论区违禁词"),
        QStringLiteral("  📜 操作审计日志"),
    };
    const QString adminBtnQss = QStringLiteral(
        "QPushButton { background:transparent; color:#C4D2E8; text-align:left; padding:10px 12px;"
        "border-radius:10px; font-size:13px; font-weight:600; border:1px solid transparent; }"
        "QPushButton:hover { background:rgba(124,58,237,0.18); color:#FFFFFF; }"
        "QPushButton[active=\"true\"] { background:rgba(124,58,237,0.42); color:#FFFFFF;"
        "border-color:rgba(167,139,250,0.55); font-weight:800; }");

    adminNavButtons_.clear();
    for (int k = 0; k < adminTabTitles.size(); ++k) {
        auto* abtn = new QPushButton(adminTabTitles[k], adminNavPane);
        abtn->setCursor(Qt::PointingHandCursor);
        abtn->setMinimumHeight(40);
        abtn->setStyleSheet(adminBtnQss);
        abtn->setProperty("active", k == 0);
        connect(abtn, &QPushButton::clicked, this, [this, k]() {
            if (!adminModeActive_) {
                setAdminWorkspaceMode(true);
            }
            if (adminPage_ != nullptr) adminPage_->switchSubTab(k);
            updateAdminNavSelection(k);
        });
        adminNavCol->addWidget(abtn);
        adminNavButtons_.append(abtn);
    }

    adminNavCol->addSpacing(10);
    auto* adminSep = new QFrame(adminNavPane);
    adminSep->setFrameShape(QFrame::HLine);
    adminSep->setStyleSheet(QStringLiteral("background-color:rgba(255,255,255,0.10); max-height:1px; border:none;"));
    adminNavCol->addWidget(adminSep);
    adminNavCol->addSpacing(6);

    auto* toolSec = new QLabel(QStringLiteral("模式与切换"), adminNavPane);
    toolSec->setStyleSheet(QStringLiteral("color:#8B9EC0; font-size:10.5px; font-weight:700;"
                                          "padding-left:6px; background:transparent;"));
    adminNavCol->addWidget(toolSec);

    auto makeAdminUtilBtn = [adminNavPane](const QString& text, const QString& colorHex) {
        auto* b = new QPushButton(text, adminNavPane);
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumHeight(36);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background:rgba(255,255,255,0.06); color:%1; text-align:left;"
            "padding:7px 12px; border-radius:9px; font-size:12.5px; font-weight:700;"
            "border:1px solid rgba(255,255,255,0.09); }"
            "QPushButton:hover { background:rgba(255,255,255,0.14); color:#FFFFFF; }")
                             .arg(colorHex));
        return b;
    };

    auto* previewUserBtn = makeAdminUtilBtn(QStringLiteral("  👁 预览用户端视图"), QStringLiteral("#93C5FD"));
    connect(previewUserBtn, &QPushButton::clicked, this, [this]() {
        setAdminWorkspaceMode(false);
        switchToPage(0);
    });
    auto* openWebBtn = makeAdminUtilBtn(QStringLiteral("  🌐 打开 Web 管理后台"), QStringLiteral("#C4B5FD"));
    connect(openWebBtn, &QPushButton::clicked, this, [this]() {
        ensurePage(7);
        if (adminPage_ != nullptr) adminPage_->openWebAdmin();
    });
    auto* exitAdminBtn = makeAdminUtilBtn(QStringLiteral("  🚪 退出管理员模式"), QStringLiteral("#FCA5A5"));
    connect(exitAdminBtn, &QPushButton::clicked, this, [this]() {
        if (session_ != nullptr) session_->logout();
        setAdminWorkspaceMode(false);
        showAuthPage();
    });

    adminNavCol->addWidget(previewUserBtn);
    adminNavCol->addWidget(openWebBtn);
    adminNavCol->addWidget(exitAdminBtn);
    adminNavCol->addStretch(1);

    sidebarNavStack_->addWidget(userNavPane);
    sidebarNavStack_->addWidget(adminNavPane);
    vbox2->addWidget(sidebarNavStack_, 1);

    scroll->setWidget(navHost);
    vbox->addWidget(scroll, 1);

    // 账号卡与信息卡固定在底部，不随导航滚动
    auto* bottomBox = new QWidget(sidebar);
    bottomBox->setStyleSheet(QStringLiteral("background: transparent;"));
    bottomBox->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    bottomBox->setMinimumHeight(128);  // 账户卡 56 + 信息卡 + 间距，避免被布局压缩
    auto* bottomLayout = new QVBoxLayout(bottomBox);
    bottomLayout->setContentsMargins(15, 6, 15, 12);
    bottomLayout->setSpacing(8);

    auto* infoCard = new QFrame(bottomBox);
    infoCard->setObjectName(QStringLiteral("SidebarInfoCard"));
    infoCard->setStyleSheet(QStringLiteral(
        "QFrame#SidebarInfoCard { background: rgba(255, 255, 255, 0.045);"
        "border: 1px solid rgba(255, 255, 255, 0.075); border-radius: 12px; }"));
    auto* infoLayout = new QVBoxLayout(infoCard);
    infoLayout->setContentsMargins(13, 9, 13, 10);
    infoLayout->setSpacing(3);
    auto* infoTitle = new QLabel(QStringLiteral("● 在线地图与 AI 引擎就绪"), infoCard);
    infoTitle->setStyleSheet(QStringLiteral("color:#3DDC97; font-size:10.5px; font-weight:700;"
                                            "border:none; background:transparent;"));
    auto* infoDesc = new QLabel(QStringLiteral("C++17 · Qt 6 · 全自研算法"), infoCard);
    infoDesc->setWordWrap(true);
    infoDesc->setStyleSheet(QStringLiteral("color:#6E84A1; font-size:10.5px; border:none;"
                                           "background:transparent;"));
    infoLayout->addWidget(infoTitle);
    infoLayout->addWidget(infoDesc);

    bottomLayout->addWidget(createAccountCard());
    bottomLayout->addWidget(infoCard);
    vbox->addWidget(bottomBox);

    return sidebar;
}

QWidget* UnifiedAppWindow::createAccountCard() {
    auto* card = new QPushButton(this);
    card->setObjectName(QStringLiteral("SidebarAccountCard"));
    card->setCursor(Qt::PointingHandCursor);
    card->setMinimumHeight(56);
    card->setMaximumHeight(56);
    card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    card->setToolTip(QStringLiteral("打开个人中心：查看资料、兴趣画像、收藏足迹与系统设置"));
    card->setStyleSheet(QStringLiteral(
        "QPushButton#SidebarAccountCard { background: rgba(255,255,255,0.055);"
        "border: 1px solid rgba(255,255,255,0.075); border-radius: 12px; text-align:left; padding:0; }"
        "QPushButton#SidebarAccountCard:hover { background: rgba(255,255,255,0.11);"
        "border-color: rgba(91,140,255,0.60); }"));

    auto* row = new QHBoxLayout(card);
    row->setContentsMargins(10, 8, 10, 8);
    row->setSpacing(9);

    accountAvatar_ = new QLabel(card);
    accountAvatar_->setFixedSize(38, 38);
    accountAvatar_->setPixmap(makeUserAvatarPixmap(QString(), 38, 0));
    row->addWidget(accountAvatar_);

    auto* col = new QVBoxLayout();
    col->setSpacing(1);
    accountName_ = new QLabel(QStringLiteral("游客（未登录）"), card);
    accountName_->setStyleSheet(QStringLiteral(
        "color:#F2F6FC; font-size:12.5px; font-weight:700; border:none; background:transparent;"));
    accountHint_ = new QLabel(QStringLiteral("点击登录 / 注册"), card);
    accountHint_->setStyleSheet(QStringLiteral(
        "color:#7E93AE; font-size:10.5px; border:none; background:transparent;"));
    col->addWidget(accountName_);
    col->addWidget(accountHint_);
    row->addLayout(col, 1);

    connect(card, &QPushButton::clicked, this, [this]() {
        // 游客态先引导去登录；已登录才进个人中心
        if (session_ == nullptr || !session_->isLoggedIn()) {
            showAuthPage();
        } else {
            switchToPage(5);
        }
    });
    return card;
}

bool UnifiedAppWindow::loginForDemo(const QString& name, const QString& password, bool remember) {
    // 演示登录也走登录页表单：失败时行内红字与红框就是用户会看到的那个状态，
    // 而不是绕过界面在后台默默失败。remember=true 等价于用户勾选「记住账号」。
    if (authPage_ == nullptr) return false;
    const bool ok = authPage_->loginWith(name, password, remember);
    if (ok) enterApp();
    return ok;
}

bool UnifiedAppWindow::selectRegion(const QString& province, const QString& city) {
    bool ok = false;
    if (recommendPage_ != nullptr) {
        ok = recommendPage_->selectRegion(province, city) || ok;
    }
    ensurePage(2);  // 导航页是懒创建的，筛地区前先把它建出来
    if (routePage_ != nullptr) {
        // 园区目录用的是城市名（如「杭州」），有市名按市筛，否则按省名做前缀匹配
        const QString target = city.isEmpty() ? province : city;
        if (!target.isEmpty()) ok = routePage_->selectRegion(target) || ok;
    }
    return ok;
}

void UnifiedAppWindow::showAuthPage() {
    if (authPage_ == nullptr || rootStack_ == nullptr) return;
    // 从主界面回去时按钮语义变成「返回」，启动时才是「先逛逛」
    authPage_->setSkipText(QStringLiteral("返回主界面"));
    authPage_->refresh();
    motion::switchStack(rootStack_, 0, motion::Axis::Fade);
    authPage_->focusLogin();
}

void UnifiedAppWindow::showRegisterTab() {
    if (authPage_ == nullptr || rootStack_ == nullptr) return;
    // 只切换标签，不改「先逛逛」文案：启动时它就是启动门
    rootStack_->setCurrentIndex(0);
    authPage_->refresh();
    authPage_->showRegisterTab();
}

void UnifiedAppWindow::showAdminAuthTab() {
    if (authPage_ == nullptr || rootStack_ == nullptr) return;
    rootStack_->setCurrentIndex(0);
    authPage_->refresh();
    authPage_->showAdminTab();
}

void UnifiedAppWindow::setAdminWorkspaceMode(bool adminMode) {
    const bool allowed = (session_ != nullptr && session_->isLoggedIn() && session_->isAdmin());
    const bool nextMode = adminMode && allowed;
    const bool changed = (nextMode != adminModeActive_);
    adminModeActive_ = nextMode;
    updateWorkspaceChrome();
    if (adminModeActive_) {
        QWidget* target = ensurePage(7);
        const int stackIdx = (stack_ != nullptr && target != nullptr) ? stack_->indexOf(target) : -1;
        if (adminPage_ != nullptr && (changed || stack_ == nullptr || stack_->currentWidget() != target)) {
            adminPage_->refreshAll();
        }
        if (rootStack_ != nullptr) motion::switchStack(rootStack_, 1, motion::Axis::Fade);
        if (stack_ != nullptr && stackIdx >= 0 && stack_->currentWidget() != target) {
            motion::switchStack(stack_, stackIdx, motion::Axis::Vertical);
            if (adminPage_ != nullptr) adminPage_->switchSubTab(0);
            updateAdminNavSelection(0);
        }
    } else if (stack_ != nullptr && adminPage_ != nullptr && stack_->currentWidget() == adminPage_) {
        switchToPage(0);
    }
}

void UnifiedAppWindow::updateWorkspaceChrome() {
    const bool isAdmin = (session_ != nullptr && session_->isLoggedIn() && session_->isAdmin());
    if (sidebarNavStack_ != nullptr) {
        sidebarNavStack_->setCurrentIndex(adminModeActive_ ? 1 : 0);
    }
    if (brandTitleLbl_ != nullptr) {
        brandTitleLbl_->setText(adminModeActive_ ? QStringLiteral("智游 · Admin")
                                                 : QStringLiteral("智游 · TravelAI"));
    }
    if (brandSubLbl_ != nullptr) {
        brandSubLbl_->setText(adminModeActive_ ? QStringLiteral("管理员端 · 数据治理控制台")
                                               : QStringLiteral("用户端 · 智能出行平台"));
    }
    setWindowTitle(adminModeActive_
                       ? QStringLiteral("智游 · 管理员控制台 (Admin Mode)")
                       : QStringLiteral("智游 · 个性化旅游系统 (用户端)"));
    if (adminPreviewBanner_ != nullptr) {
        adminPreviewBanner_->setVisible(isAdmin && !adminModeActive_);
        if (isAdmin && adminPreviewLabel_ != nullptr) {
            const ts::UserRecord* me = session_->currentUser();
            const QString who = me ? QString::fromStdString(me->name) : QStringLiteral("admin");
            adminPreviewLabel_->setText(
                QStringLiteral("🛡 当前正以管理员（%1）身份预览用户端视图 · 前台改动与后台实时同步").arg(who));
        }
    }
}

bool UnifiedAppWindow::enterApp() {
    if (rootStack_ == nullptr) return false;
    motion::switchStack(rootStack_, 1, motion::Axis::Fade);
    refreshAccountCard();
    revealHomeOnce();
    return true;
}

void UnifiedAppWindow::revealHomeOnce() {
    if (homeRevealed_ || stack_ == nullptr || homePage_ == nullptr ||
        stack_->currentWidget() != homePage_) {
        return;
    }
    if (rootStack_ == nullptr || rootStack_->currentIndex() != 1 || !isVisible()) return;
    homeRevealed_ = true;
    motion::reveal(homeCards_, 40);
}

void UnifiedAppWindow::refreshAccountCard() {
    if (accountName_ == nullptr || accountAvatar_ == nullptr) return;
    const ts::UserRecord* me = (session_ != nullptr) ? session_->currentUser() : nullptr;
    const bool isAdmin = (me != nullptr && me->role == ts::UserRole::kAdmin);
    if (me != nullptr) {
        const QString name = QString::fromStdString(me->name);
        accountAvatar_->setPixmap(
            makeAvatarPixmap(session_->avatarPathFor(me->uid), name, 38, me->uid));
        accountName_->setText(name);
        accountHint_->setText(isAdmin ? QStringLiteral("管理员 · 个人中心")
                                      : QStringLiteral("普通用户 · 个人中心"));
        accountHint_->setStyleSheet(
            isAdmin ? QStringLiteral("color:#A78BFA; font-size:10.5px; font-weight:700; border:none; background:transparent;")
                    : QStringLiteral("color:#7E93AE; font-size:10.5px; border:none; background:transparent;"));
    } else {
        accountAvatar_->setPixmap(makeUserAvatarPixmap(QString(), 38, 0));
        accountName_->setText(QStringLiteral("游客（未登录）"));
        accountHint_->setText(QStringLiteral("点击登录 / 注册"));
        accountHint_->setStyleSheet(QStringLiteral(
            "color:#7E93AE; font-size:10.5px; border:none; background:transparent;"));
    }

    // 退出管理员身份或切换普通用户时，自动退出管理员工作区
    if (!isAdmin && adminModeActive_) {
        adminModeActive_ = false;
    }
    if (!isAdmin && stack_ != nullptr && adminPage_ != nullptr &&
        stack_->currentWidget() == adminPage_) {
        switchToPage(0);
    }
    updateWorkspaceChrome();
}

QWidget* UnifiedAppWindow::createMetricCard(const QString& value,
                                            const QString& title,
                                            const QString& subtitle,
                                            const QString& accentColor) {
    // 指标卡：不再用「顶部 3px 彩色条」——那是后台模板的记认特征。
    // 改成「一颗彩色圆点 + 深墨色大数字」，颜色只做点缀，卡片靠描边和投影浮起来。
    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("MetricCard"));
    card->setStyleSheet(QStringLiteral(
        "QFrame#MetricCard { background:#FFFFFF; border:1px solid %1; border-radius:15px; }"
        "QFrame#MetricCard:hover { border:1px solid #C9D8F3; }")
                            .arg(QString::fromUtf8(line::kHair)));
    applySoftShadow(card);
    card->setProperty("hoverLift", true);
    homeCards_.append(card);

    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(18, 15, 18, 16);
    layout->setSpacing(5);

    auto* headRow = new QHBoxLayout();
    headRow->setSpacing(7);
    auto* dot = new QLabel(card);
    dot->setFixedSize(7, 7);
    dot->setStyleSheet(QStringLiteral("background:%1; border-radius:3px;").arg(accentColor));
    auto* titleLbl = new QLabel(title, card);
    titleLbl->setStyleSheet(QStringLiteral("font-size:12px; font-weight:700; color:%1;"
                                           "border:none; background:transparent;")
                                .arg(QString::fromUtf8(ink::kMuted)));
    headRow->addWidget(dot);
    headRow->addWidget(titleLbl);
    headRow->addStretch(1);

    auto* valLbl = new QLabel(value, card);
    valLbl->setStyleSheet(QStringLiteral("font-size:23px; font-weight:800; color:%1;"
                                         "border:none; background:transparent;")
                              .arg(QString::fromUtf8(ink::kTitle)));
    auto* subLbl = new QLabel(subtitle, card);
    subLbl->setStyleSheet(QStringLiteral("font-size:11.5px; color:%1; border:none;"
                                         "background:transparent;")
                              .arg(QString::fromUtf8(ink::kFaint)));
    subLbl->setWordWrap(true);

    layout->addLayout(headRow);
    layout->addWidget(valLbl);
    layout->addWidget(subLbl);
    return card;
}

QWidget* UnifiedAppWindow::createJourneyCard(const QString& stepBadge,
                                             const QString& title,
                                             const QString& desc,
                                             const QString& ctaText,
                                             const QString& badgeBg,
                                             const QString& badgeFg,
                                             const QString& btnRole,
                                             int targetPageIndex,
                                             bool triggerRouteDemo) {
    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("JourneyCard"));
    card->setStyleSheet(QStringLiteral(
        "QFrame#JourneyCard { background:#FFFFFF; border:1px solid %1; border-radius:16px; }"
        "QFrame#JourneyCard:hover { border:1px solid #C9D8F3; }")
                            .arg(QString::fromUtf8(line::kHair)));
    applySoftShadow(card);
    card->setProperty("hoverLift", true);
    homeCards_.append(card);

    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(9);

    auto* badge = new QLabel(stepBadge, card);
    badge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    styleChip(badge, badgeFg, badgeBg);
    layout->addWidget(badge);

    auto* titleLbl = new QLabel(title, card);
    titleLbl->setStyleSheet(QStringLiteral("font-size:16px; font-weight:800; color:%1;"
                                           "border:none; background:transparent;")
                                .arg(QString::fromUtf8(ink::kTitle)));
    layout->addWidget(titleLbl);

    auto* descLbl = new QLabel(desc, card);
    descLbl->setWordWrap(true);
    descLbl->setStyleSheet(QStringLiteral("font-size:12.5px; color:%1; border:none;"
                                          "background:transparent;")
                               .arg(QString::fromUtf8(ink::kMuted)));
    layout->addWidget(descLbl, 1);

    auto* btn = new QPushButton(ctaText, card);
    if (!btnRole.isEmpty()) {
        btn->setProperty("role", btnRole);
    }
    btn->setCursor(Qt::PointingHandCursor);
    btn->setMinimumHeight(36);
    connect(btn, &QPushButton::clicked, this, [this, targetPageIndex, triggerRouteDemo]() {
        switchToPage(targetPageIndex);
        if (triggerRouteDemo && routePage_) {
            QTimer::singleShot(120, routePage_, &MainWindow::runDemo);
        }
    });
    layout->addWidget(btn);
    return card;
}

QWidget* UnifiedAppWindow::createQuickSpotCard(const QString& name,
                                               const QString& city,
                                               const QString& tag,
                                               const QString& rating,
                                               const QString& accentColor,
                                               double wgsLat,
                                               double wgsLon,
                                               bool isCampus) {
    auto* btn = new QPushButton();
    btn->setObjectName(QStringLiteral("QuickSpotBtn"));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedHeight(74);
    // 去掉左侧 4px 彩条，改成统一的发丝描边 + 悬停变亮，颜色只留在评分与箭头
    btn->setStyleSheet(QStringLiteral(
        "QPushButton#QuickSpotBtn { background:#FFFFFF; border:1px solid %1;"
        "border-radius:13px; text-align:left; padding:0px; min-height:74px; }"
        "QPushButton#QuickSpotBtn:hover { background:#FBFDFF; border:1px solid #C4D5F4; }")
                           .arg(QString::fromUtf8(line::kHair)));
    applySoftShadow(btn);
    homeCards_.append(btn);

    auto* vbox = new QVBoxLayout(btn);
    vbox->setContentsMargins(15, 11, 15, 11);
    vbox->setSpacing(4);

    auto* topRow = new QHBoxLayout();
    auto* nameLbl = new QLabel(name, btn);
    nameLbl->setStyleSheet(QStringLiteral("font-size:14px; font-weight:800; color:%1;"
                                          "border:none; background:transparent;")
                               .arg(QString::fromUtf8(ink::kTitle)));
    auto* ratingLbl = new QLabel(rating, btn);
    ratingLbl->setStyleSheet(QStringLiteral("font-size:12px; font-weight:700; color:%1;"
                                            "border:none; background:transparent;")
                                 .arg(QString::fromUtf8(brand::kSand)));
    topRow->addWidget(nameLbl);
    topRow->addStretch();
    topRow->addWidget(ratingLbl);

    auto* botRow = new QHBoxLayout();
    auto* cityLbl = new QLabel(city + QStringLiteral(" · ") + tag, btn);
    cityLbl->setStyleSheet(QStringLiteral("font-size:12px; color:%1; border:none;"
                                          "background:transparent;")
                               .arg(QString::fromUtf8(ink::kMuted)));
    auto* goLbl = new QLabel(QStringLiteral("实景定位 →"), btn);
    goLbl->setStyleSheet(QStringLiteral("font-size:11.5px; font-weight:700; color:%1;"
                                        "border:none; background:transparent;")
                             .arg(accentColor));
    botRow->addWidget(cityLbl);
    botRow->addStretch();
    botRow->addWidget(goLbl);

    vbox->addLayout(topRow);
    vbox->addLayout(botRow);

    connect(btn, &QPushButton::clicked, this, [this, name, city, wgsLat, wgsLon, isCampus]() {
        switchToPage(2);
        if (routePage_) {
            routePage_->focusAttraction(name, city, wgsLat, wgsLon, isCampus);
        }
    });
    return btn;
}

QWidget* UnifiedAppWindow::createHomePage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* container = new QWidget();
    container->setObjectName(QStringLiteral("HomeContainer"));
    container->setStyleSheet(QStringLiteral("QWidget#HomeContainer { background-color: %1; }")
                                .arg(QString::fromUtf8(bg::kCanvas)));
    auto* root = new QVBoxLayout(container);
    root->setContentsMargins(26, 22, 26, 24);
    root->setSpacing(18);

    // 1. 旗舰 Hero 横幅：深海渐变 + 双色极光 + 点阵 + 右侧航线母题（与开屏同一套语言）
    auto* hero = new GradientPanel(GradientPanel::Surface::Hero, container);
    hero->setObjectName(QStringLiteral("HeroCard"));
    applyCardShadow(hero, 30, 10, 38);

    auto* heroLayout = new QVBoxLayout(hero);
    heroLayout->setContentsMargins(30, 26, 30, 26);
    heroLayout->setSpacing(10);

    auto* heroTag = new QLabel(QStringLiteral("✦ 全流程智能出行助手 · 高德实景地图 + 真实大模型 AIGC"), hero);
    heroTag->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    heroTag->setStyleSheet(QStringLiteral(
        "background: rgba(255,255,255,0.10); color:#CFE4F8; padding:5px 13px;"
        "border-radius:999px; font-size:11.5px; font-weight:600;"
        "border:1px solid rgba(255,255,255,0.16);"));
    heroLayout->addWidget(heroTag);

    auto* heroTitle = new QLabel(QStringLiteral("开启你的下一段个性化旅程"), hero);
    heroTitle->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:28px; font-weight:800;"
                                            "border:none; background:transparent;"));
    heroLayout->addWidget(heroTitle);

    auto* heroSub = new QLabel(
        QStringLiteral("融合 459 个精准分类景点 GCJ-02 米级纠偏、高德平面/卫星实景与真实道路骨架提取、"
                       "30 篇真实深度游记与 4 大云端真视频 / 2.5D 物理动效 AI 影院，核心算法全自研。"),
        hero);
    heroSub->setWordWrap(true);
    heroSub->setStyleSheet(QStringLiteral("color: rgba(226,238,252,0.86); font-size:13px;"
                                          "border:none; background:transparent;"));
    heroLayout->addWidget(heroSub);

    auto* heroBtns = new QHBoxLayout();
    heroBtns->setSpacing(10);

    auto* startRecBtn = new QPushButton(QStringLiteral("发现热门景点"), hero);
    startRecBtn->setCursor(Qt::PointingHandCursor);
    startRecBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#FFFFFF; color:%1; border:none; border-radius:10px;"
        "padding:10px 22px; font-size:13px; font-weight:700; }"
        "QPushButton:hover { background:#EAF1FF; }"
        "QPushButton:pressed { background:#DCE7FF; }")
                                   .arg(QString::fromUtf8(brand::kDeep)));
    connect(startRecBtn, &QPushButton::clicked, this, [this]() { switchToPage(1); });

    // 三个次要动作统一成「玻璃按钮」：同一套材质，只靠文字区分，
    // 比原来白/紫/绿三种半透明色块安静得多，也不会抢主按钮的视觉重心
    auto makeGlassButton = [hero](const QString& text) {
        auto* btn = new QPushButton(text, hero);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: rgba(255,255,255,0.10); color:#F2F7FF;"
            "border:1px solid rgba(255,255,255,0.22); border-radius:10px;"
            "padding:10px 20px; font-size:13px; font-weight:600; }"
            "QPushButton:hover { background: rgba(255,255,255,0.18);"
            "border-color: rgba(255,255,255,0.36); }"
            "QPushButton:pressed { background: rgba(255,255,255,0.08); }"));
        return btn;
    };

    auto* startDemoBtn = makeGlassButton(QStringLiteral("高德实景路网演示"));
    connect(startDemoBtn, &QPushButton::clicked, this, [this]() {
        switchToPage(2);
        if (routePage_) {
            QTimer::singleShot(120, routePage_, &MainWindow::runDemo);
        }
    });

    auto* startAigcBtn = makeGlassButton(QStringLiteral("体验 AI 旅游动画"));
    connect(startAigcBtn, &QPushButton::clicked, this, [this]() {
        switchToPage(3);
        if (diaryPage_) {
            QTimer::singleShot(80, diaryPage_, &DiaryMainWindow::runAigcDemo);
        }
    });

    auto* startChatBtn = makeGlassButton(QStringLiteral("AI 全模型对话规划"));
    connect(startChatBtn, &QPushButton::clicked, this, [this]() { switchToPage(4); });

    heroBtns->addWidget(startRecBtn);
    heroBtns->addWidget(startDemoBtn);
    heroBtns->addWidget(startAigcBtn);
    heroBtns->addWidget(startChatBtn);
    heroBtns->addStretch(1);
    heroLayout->addSpacing(4);
    heroLayout->addLayout(heroBtns);
    root->addWidget(hero);

    // 2. 数据概览卡片行
    auto* metricsRow = new QHBoxLayout();
    metricsRow->setSpacing(14);
    metricsRow->addWidget(createMetricCard(QStringLiteral("459 景点"),
                                           QStringLiteral("12 大标准化精准分类"),
                                           QStringLiteral("WGS-84→GCJ-02 米级纠偏 + 最小堆 Top-K 推荐"),
                                           QStringLiteral("#2A5BF7")));
    metricsRow->addWidget(createMetricCard(QStringLiteral("高德实景"),
                                           QStringLiteral("平面图 / 卫星图切换"),
                                           QStringLiteral("纯路网骨架实时提取 · 动态拥挤度混合寻路"),
                                           QStringLiteral("#0E9F6E")));
    metricsRow->addWidget(createMetricCard(QStringLiteral("真 AI 影院"),
                                           QStringLiteral("云端真视频 + 2.5D 动效"),
                                           QStringLiteral("智谱 CogVideoX / 万相 / 豆包真视频 · 30fps 物理动效"),
                                           QStringLiteral("#7C3AED")));
    metricsRow->addWidget(createMetricCard(QStringLiteral("30 篇实评"),
                                           QStringLiteral("深度游记与无损压缩"),
                                           QStringLiteral("Huffman / LZ77 持久化 + 倒排索引极速检索"),
                                           QStringLiteral("#E08A0B")));
    root->addLayout(metricsRow);

    // 3. 三阶段旅程引导卡片
    auto* secTitle = new QLabel(QStringLiteral("三步畅游 · 核心功能模块"), container);
    secTitle->setStyleSheet(QStringLiteral("font-size:15.5px; font-weight:800; color:%1; margin-top:2px;")
                              .arg(QString::fromUtf8(ink::kTitle)));
    root->addWidget(secTitle);

    auto* cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(16);
    cardsRow->addWidget(createJourneyCard(
        QStringLiteral("STEP 1 · 旅游前"),
        QStringLiteral("景点推荐与周边查询"),
        QStringLiteral("按热度、评分与个人兴趣智能推荐 Top-K 目的地；支持前缀补全与多关键字组合检索，"
                       "双击任意景点即可直达高德实景地图，并支持按真实图距离查找周边设施。"),
        QStringLiteral("进入推荐与查询 →"),
        QStringLiteral("#EBF1FF"), QStringLiteral("#1B41D6"), QString(), 1));

    cardsRow->addWidget(createJourneyCard(
        QStringLiteral("STEP 2 · 旅游中"),
        QStringLiteral("高德实景与智能路网导航"),
        QStringLiteral("内置高德高清平面图与卫星图自由切换，从纯路网图层自动提取 100% 贴合实地街道的道路骨架；"
                       "支持实时拥挤度调节、混合交通寻路与多点最优回路规划。"),
        QStringLiteral("进入实景地图导航 →"),
        QStringLiteral("#E7F8F1"), QStringLiteral("#0E9F6E"), QStringLiteral("accent"), 2, true));

    cardsRow->addWidget(createJourneyCard(
        QStringLiteral("STEP 3 · 旅游后"),
        QStringLiteral("真实游记社区与 AI 影院"),
        QStringLiteral("阅读 30 篇覆盖全国热门城市的深度游记与游客避坑实评，分类筛选一目了然；"
                       "支持 4 大云端真视频 MP4 内置播放及 30fps 2.5D 实景动态天气电影。"),
        QStringLiteral("进入游记与 AI 影院 →"),
        QStringLiteral("#F3ECFE"), QStringLiteral("#7C3AED"), QStringLiteral("purple"), 3));
    root->addLayout(cardsRow);

    // 4. 精选热门目的地 · 一键直达高德实景地图
    auto* spotTitle = new QLabel(QStringLiteral("精选实景地标 · 一键直达高德精准定位"), container);
    spotTitle->setStyleSheet(QStringLiteral("font-size:15.5px; font-weight:800; color:%1; margin-top:2px;")
                              .arg(QString::fromUtf8(ink::kTitle)));
    root->addWidget(spotTitle);

    auto* spotGrid = new QGridLayout();
    spotGrid->setHorizontalSpacing(14);
    spotGrid->setVerticalSpacing(12);
    spotGrid->addWidget(createQuickSpotCard(
        QStringLiteral("故宫博物院"), QStringLiteral("北京"), QStringLiteral("历史古建"), QStringLiteral("★ 4.9"),
        QStringLiteral("#dc2626"), 39.915833, 116.390833), 0, 0);
    spotGrid->addWidget(createQuickSpotCard(
        QStringLiteral("杭州西湖"), QStringLiteral("杭州"), QStringLiteral("湖光山色"), QStringLiteral("★ 4.8"),
        QStringLiteral("#0284c7"), 30.237500, 120.140833), 0, 1);
    spotGrid->addWidget(createQuickSpotCard(
        QStringLiteral("天坛公园"), QStringLiteral("北京"), QStringLiteral("世界遗产"), QStringLiteral("★ 4.8"),
        QStringLiteral("#d97706"), 39.882200, 116.406600), 0, 2);
    spotGrid->addWidget(createQuickSpotCard(
        QStringLiteral("安徽黄山"), QStringLiteral("黄山"), QStringLiteral("云海奇松"), QStringLiteral("★ 4.9"),
        QStringLiteral("#059669"), 30.133333, 118.166667), 1, 0);
    spotGrid->addWidget(createQuickSpotCard(
        QStringLiteral("九寨沟"), QStringLiteral("阿坝"), QStringLiteral("彩林碧水"), QStringLiteral("★ 4.9"),
        QStringLiteral("#0891b2"), 33.260000, 103.918600), 1, 1);
    spotGrid->addWidget(createQuickSpotCard(
        QStringLiteral("北京邮电大学"), QStringLiteral("北京"), QStringLiteral("智慧校园"), QStringLiteral("★ 4.9"),
        QStringLiteral("#7c3aed"), 39.961400, 116.358100, true), 1, 2);
    root->addLayout(spotGrid);

    root->addStretch(1);
    scroll->setWidget(container);
    return scroll;
}

void UnifiedAppWindow::switchToPage(int index) {
    if (!stack_ || index < 0 || index >= kPageCount) return;
    if (index == 7) {
        setAdminWorkspaceMode(true);
        return;
    }
    if (adminModeActive_) {
        adminModeActive_ = false;
        updateWorkspaceChrome();
    }
    // 页面按需创建，并通过 QStackedWidget::indexOf(target) 精确切换，不受创建顺序影响
    QWidget* target = ensurePage(index);
    if (target == nullptr) return;
    if (index == 3 && diaryPage_ != nullptr) {
        diaryPage_->reloadDiaries();
    } else if (index == 6 && communityPage_ != nullptr) {
        communityPage_->refreshAll();
    }
    const int stackIdx = stack_->indexOf(target);
    if (stackIdx < 0) return;
    // 任何页面切换都意味着「在主界面里」，顺手把启动门收起来
    if (rootStack_ != nullptr) motion::switchStack(rootStack_, 1, motion::Axis::Fade);
    motion::switchStack(stack_, stackIdx, motion::Axis::Vertical);
    updateNavSelection(index);
    revealHomeOnce();
}

void UnifiedAppWindow::showSettingsPage() {
    switchToPage(5);  // 设置挂在个人中心页内，导航高亮仍停在「个人中心」
    if (personalPage_ != nullptr) personalPage_->showSettingsPage();
}

void UnifiedAppWindow::showCommunityPage() {
    setAdminWorkspaceMode(false);
    switchToPage(6);
}

void UnifiedAppWindow::showCommunityMessagesPage() {
    showCommunityPage();
    if (communityPage_ != nullptr) communityPage_->showMessagesTab();
}

void UnifiedAppWindow::showAdminPage() {
    setAdminWorkspaceMode(true);
}

void UnifiedAppWindow::updateNavSelection(int index) {
    for (int i = 0; i < navButtons_.size(); ++i) {
        navButtons_[i]->setProperty("active", i == index);
        navButtons_[i]->style()->unpolish(navButtons_[i]);
        navButtons_[i]->style()->polish(navButtons_[i]);
    }
    if (navIndicator_ != nullptr && index >= 0 && index < navButtons_.size()) {
        navIndicator_->setCurrent(index, true);
    }
}

void UnifiedAppWindow::updateAdminNavSelection(int subTab) {
    for (int i = 0; i < adminNavButtons_.size(); ++i) {
        adminNavButtons_[i]->setProperty("active", i == subTab);
        adminNavButtons_[i]->style()->unpolish(adminNavButtons_[i]);
        adminNavButtons_[i]->style()->polish(adminNavButtons_[i]);
    }
}

}  // namespace travel::ui
