// src/ui/admin_console_page.cpp
#include "admin_console_page.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <memory>

#include "app_theme.h"
#include "local_backend.h"
#include "services/user_service.h"
#include "storage/attraction_catalog.h"
#include "user_session.h"

namespace travel::ui {

namespace {

void configureCleanTable(QTableWidget* table) {
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(34);
    table->horizontalHeader()->setHighlightSections(false);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->setStyleSheet(QStringLiteral(
        "QTableWidget { background:#FFFFFF; border:1px solid #E2E8F0; border-radius:10px; "
        "gridline-color:#F1F5F9; font-size:12.5px; color:#1E293B; }"
        "QTableWidget::item { padding:4px 8px; border-bottom:1px solid #F1F5F9; }"
        "QTableWidget::item:selected { background:#EBF3FF; color:#1E3A8A; }"
        "QHeaderView::section { background:#F8FAFC; color:#475569; font-weight:700; "
        "font-size:12px; border:none; border-bottom:1px solid #E2E8F0; padding:7px 8px; }"));
}

QTableWidgetItem* makeItem(const QString& text, const QColor& fg = QColor(), bool bold = false) {
    auto* item = new QTableWidgetItem(text);
    if (fg.isValid()) item->setForeground(fg);
    if (bold) {
        QFont f = item->font();
        f.setBold(true);
        item->setFont(f);
    }
    item->setToolTip(text);
    return item;
}

QString actionLabelZh(const QString& action) {
    if (action == QLatin1String("admin_login")) return QStringLiteral("管理员登录");
    if (action == QLatin1String("ban_user")) return QStringLiteral("封禁账号");
    if (action == QLatin1String("mute_user")) return QStringLiteral("禁言账号");
    if (action == QLatin1String("unban_user")) return QStringLiteral("解除封禁/禁言");
    if (action == QLatin1String("set_role")) return QStringLiteral("变更角色");
    if (action == QLatin1String("reset_password")) return QStringLiteral("重置口令");
    if (action == QLatin1String("delete_user")) return QStringLiteral("删除账号");
    if (action == QLatin1String("hide_comment")) return QStringLiteral("封禁屏蔽评论");
    if (action == QLatin1String("restore_comment")) return QStringLiteral("恢复评论展示");
    if (action == QLatin1String("delete_comment")) return QStringLiteral("删除评论");
    if (action == QLatin1String("scan_comments")) return QStringLiteral("全站违禁词扫描");
    if (action == QLatin1String("delete_diary")) return QStringLiteral("删除游记");
    if (action == QLatin1String("add_banned_word")) return QStringLiteral("新增违禁词");
    if (action == QLatin1String("update_banned_word")) return QStringLiteral("修改违禁词");
    if (action == QLatin1String("delete_banned_word")) return QStringLiteral("删除违禁词");
    if (action == QLatin1String("export_snapshot")) return QStringLiteral("导出数据快照");
    return action;
}

}  // namespace

AdminConsolePage::AdminConsolePage(UserSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("AdminConsoleRoot"));
    setStyleSheet(QStringLiteral("QWidget#AdminConsoleRoot { background-color:%1; }")
                      .arg(QString::fromUtf8(bg::kCanvas)));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    rootStack_ = new QStackedWidget(this);
    rootStack_->addWidget(createGuardView());
    rootStack_->addWidget(createConsoleView());
    root->addWidget(rootStack_);

    if (session_ != nullptr) {
        connect(session_, &UserSession::currentUserChanged, this, [this](int) {
            if (isVisible()) {
                refreshAll();
            } else {
                travel::net::RemoteStore* store = nullptr;
                QString err;
                const bool ok = ensureAdminRemote(&store, &err);
                if (!ok && guardDesc_ != nullptr) guardDesc_->setText(err);
                if (rootStack_ != nullptr) rootStack_->setCurrentIndex(ok ? 1 : 0);
            }
        });
    }
    // 构造阶段先只切换权限视图，避免预热阶段提前发起多轮网络请求；切入该页时由 switchToPage(6) 触发 refreshAll()
    {
        travel::net::RemoteStore* store = nullptr;
        QString err;
        const bool ok = ensureAdminRemote(&store, &err);
        if (!ok && guardDesc_ != nullptr) guardDesc_->setText(err);
        if (rootStack_ != nullptr) rootStack_->setCurrentIndex(ok ? 1 : 0);
    }

    syncNam_ = new QNetworkAccessManager(this);
    liveSyncTimer_ = new QTimer(this);
    liveSyncTimer_->setInterval(3000);
    connect(liveSyncTimer_, &QTimer::timeout, this, &AdminConsolePage::pollLiveSync);
    liveSyncTimer_->start();
}

QWidget* AdminConsolePage::createGuardView() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(40, 40, 40, 40);
    layout->addStretch(1);

    auto* card = new QFrame(page);
    card->setObjectName(QStringLiteral("AdminGuardCard"));
    card->setMinimumWidth(560);
    card->setMaximumWidth(660);
    card->setStyleSheet(QStringLiteral(
        "QFrame#AdminGuardCard { background:#FFFFFF; border:1px solid %1; border-radius:16px; }")
                            .arg(QString::fromUtf8(line::kHair)));
    applySoftShadow(card);

    auto* col = new QVBoxLayout(card);
    col->setContentsMargins(30, 28, 30, 28);
    col->setSpacing(12);

    auto* badge = new QLabel(QStringLiteral("🛡 管理员专属控制中心"), card);
    badge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    styleChip(badge, QStringLiteral("#7C3AED"), QStringLiteral("#F3ECFE"));
    col->addWidget(badge);

    guardTitle_ = new QLabel(QStringLiteral("需要管理员身份并连接后端服务"), card);
    guardTitle_->setStyleSheet(QStringLiteral("font-size:19px; font-weight:800; color:%1;"
                                              "background:transparent;")
                                   .arg(QString::fromUtf8(ink::kTitle)));
    col->addWidget(guardTitle_);

    guardDesc_ = new QLabel(
        QStringLiteral("请使用管理员账号（默认 admin / admin123456）在服务器在线模式下登录，"
                       "即可读取全站用户数据、执行封禁/禁言、治理评论与配置违禁词库。"),
        card);
    guardDesc_->setWordWrap(true);
    guardDesc_->setStyleSheet(QStringLiteral("font-size:13px; color:%1; line-height:1.6;"
                                             "background:transparent;")
                                  .arg(QString::fromUtf8(ink::kMuted)));
    col->addWidget(guardDesc_);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(10);
    auto* bootBtn = new QPushButton(QStringLiteral("🚀 启动本地后端"), card);
    bootBtn->setCursor(Qt::PointingHandCursor);
    bootBtn->setMinimumHeight(38);
    connect(bootBtn, &QPushButton::clicked, this, &AdminConsolePage::onStartLocalBackend);

    guardLoginBtn_ = new QPushButton(QStringLiteral("🔐 管理员登录"), card);
    guardLoginBtn_->setProperty("role", "secondary");
    guardLoginBtn_->setCursor(Qt::PointingHandCursor);
    guardLoginBtn_->setMinimumHeight(38);
    connect(guardLoginBtn_, &QPushButton::clicked, this, &AdminConsolePage::loginRequested);

    auto* webBtn = new QPushButton(QStringLiteral("🌐 Web 管理后台"), card);
    webBtn->setProperty("role", "secondary");
    webBtn->setCursor(Qt::PointingHandCursor);
    webBtn->setMinimumHeight(38);
    connect(webBtn, &QPushButton::clicked, this, &AdminConsolePage::onOpenWebAdmin);

    btnRow->addWidget(bootBtn);
    btnRow->addWidget(guardLoginBtn_);
    btnRow->addWidget(webBtn);
    btnRow->addStretch(1);
    col->addSpacing(4);
    col->addLayout(btnRow);

    auto* centerRow = new QHBoxLayout();
    centerRow->addStretch(1);
    centerRow->addWidget(card);
    centerRow->addStretch(1);
    layout->addLayout(centerRow);
    layout->addStretch(1);
    return page;
}

QWidget* AdminConsolePage::createConsoleView() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);

    layout->addWidget(createHeaderCard());
    layout->addWidget(createKpiRow());

    tabs_ = new QTabWidget(page);
    tabs_->setDocumentMode(true);
    tabs_->setStyleSheet(QStringLiteral(
        "QTabWidget::pane { border:1px solid #E2E8F0; border-radius:12px; background:#FFFFFF; "
        "margin-top:-1px; }"
        "QTabBar::tab { background:#F1F5F9; color:#475569; padding:9px 18px; margin-right:6px; "
        "border-top-left-radius:10px; border-top-right-radius:10px; font-weight:700; font-size:13px; }"
        "QTabBar::tab:selected { background:#FFFFFF; color:#1D4ED8; border:1px solid #E2E8F0; "
        "border-bottom:2px solid #2563EB; }"
        "QTabBar::tab:hover:!selected { background:#E2E8F0; color:#0F172A; }"));
    tabs_->addTab(createUsersTab(), QStringLiteral("👥 用户数据与封禁管理"));
    tabs_->addTab(createDiariesTab(), QStringLiteral("📝 游记内容管理"));
    tabs_->addTab(createCommentsTab(), QStringLiteral("💬 评论审核与封禁删除"));
    tabs_->addTab(createBannedWordsTab(), QStringLiteral("🚫 评论区违禁词设置"));
    tabs_->addTab(createLogsTab(), QStringLiteral("📜 管理员操作审计日志"));
    connect(tabs_, &QTabWidget::currentChanged, this, &AdminConsolePage::subTabChanged);
    layout->addWidget(tabs_, 1);

    return page;
}

QWidget* AdminConsolePage::createHeaderCard() {
    auto* hero = new GradientPanel(GradientPanel::Surface::Hero, this);
    hero->setObjectName(QStringLiteral("AdminHeaderCard"));
    applyCardShadow(hero, 22, 6, 28);

    auto* row = new QHBoxLayout(hero);
    row->setContentsMargins(22, 16, 22, 16);
    row->setSpacing(14);

    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(4);

    auto* titleRow = new QHBoxLayout();
    titleRow->setSpacing(10);
    auto* title = new QLabel(QStringLiteral("🛡 管理员模式 · 全站数据治理与内容审核中心"), hero);
    title->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:19px; font-weight:800;"
                                        "background:transparent; border:none;"));
    serverStatusPill_ = new QLabel(QStringLiteral("● 在线连接"), hero);
    serverStatusPill_->setStyleSheet(QStringLiteral(
        "background:rgba(16,185,129,0.22); color:#6EE7B7; border:1px solid rgba(110,231,183,0.4);"
        "border-radius:999px; padding:2px 10px; font-size:11.5px; font-weight:700;"));
    titleRow->addWidget(title);
    titleRow->addWidget(serverStatusPill_);
    titleRow->addStretch(1);

    headerSub_ = new QLabel(QStringLiteral("当前管理员：admin · 读取用户档案 / 封禁禁言账号 / 封禁删除评论 / 违禁词拦截规则"), hero);
    headerSub_->setStyleSheet(QStringLiteral("color:rgba(226,238,252,0.85); font-size:12px;"
                                             "background:transparent; border:none;"));
    leftCol->addLayout(titleRow);
    leftCol->addWidget(headerSub_);
    row->addLayout(leftCol, 1);

    auto* webBtn = new QPushButton(QStringLiteral("🌐 打开 Web 管理后台"), hero);
    webBtn->setCursor(Qt::PointingHandCursor);
    webBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.14); color:#FFFFFF;"
        "border:1px solid rgba(255,255,255,0.28); border-radius:9px;"
        "padding:8px 14px; font-size:12.5px; font-weight:700; }"
        "QPushButton:hover { background:rgba(255,255,255,0.24); }"));
    connect(webBtn, &QPushButton::clicked, this, &AdminConsolePage::onOpenWebAdmin);

    auto* refreshBtn = new QPushButton(QStringLiteral("↻ 刷新全部"), hero);
    refreshBtn->setCursor(Qt::PointingHandCursor);
    refreshBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#FFFFFF; color:#1E3A8A; border:none; border-radius:9px;"
        "padding:8px 16px; font-size:12.5px; font-weight:800; }"
        "QPushButton:hover { background:#EBF3FF; }"));
    connect(refreshBtn, &QPushButton::clicked, this, &AdminConsolePage::refreshAll);

    row->addWidget(webBtn);
    row->addWidget(refreshBtn);
    return hero;
}

QWidget* AdminConsolePage::createKpiRow() {
    auto* wrap = new QWidget(this);
    auto* row = new QHBoxLayout(wrap);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(12);

    auto makeKpi = [this](const QString& title, const QString& dotColor,
                          QLabel** outVal, QLabel** outSub) {
        auto* card = new QFrame(this);
        card->setObjectName(QStringLiteral("AdminKpiCard"));
        card->setStyleSheet(QStringLiteral(
            "QFrame#AdminKpiCard { background:#FFFFFF; border:1px solid %1; border-radius:12px; }")
                                .arg(QString::fromUtf8(line::kHair)));
        applySoftShadow(card);
        auto* col = new QVBoxLayout(card);
        col->setContentsMargins(15, 11, 15, 11);
        col->setSpacing(3);

        auto* top = new QHBoxLayout();
        top->setSpacing(6);
        auto* dot = new QLabel(card);
        dot->setFixedSize(7, 7);
        dot->setStyleSheet(QStringLiteral("background:%1; border-radius:3px;").arg(dotColor));
        auto* lbl = new QLabel(title, card);
        lbl->setStyleSheet(QStringLiteral("font-size:11.5px; font-weight:700; color:%1;"
                                          "background:transparent;")
                               .arg(QString::fromUtf8(ink::kMuted)));
        top->addWidget(dot);
        top->addWidget(lbl);
        top->addStretch(1);

        *outVal = new QLabel(QStringLiteral("0"), card);
        (*outVal)->setStyleSheet(QStringLiteral("font-size:21px; font-weight:800; color:%1;"
                                                "background:transparent;")
                                     .arg(QString::fromUtf8(ink::kTitle)));
        *outSub = new QLabel(QStringLiteral("—"), card);
        (*outSub)->setStyleSheet(QStringLiteral("font-size:11px; color:%1; background:transparent;")
                                     .arg(QString::fromUtf8(ink::kFaint)));
        col->addLayout(top);
        col->addWidget(*outVal);
        col->addWidget(*outSub);
        return card;
    };

    row->addWidget(makeKpi(QStringLiteral("注册用户总数"), QStringLiteral("#2563EB"),
                           &kpiUsersVal_, &kpiUsersSub_));
    row->addWidget(makeKpi(QStringLiteral("封禁与禁言账号"), QStringLiteral("#DC2626"),
                           &kpiBanVal_, &kpiBanSub_));
    row->addWidget(makeKpi(QStringLiteral("全站评论与屏蔽"), QStringLiteral("#D97706"),
                           &kpiCommentsVal_, &kpiCommentsSub_));
    row->addWidget(makeKpi(QStringLiteral("违禁词库与命中"), QStringLiteral("#7C3AED"),
                           &kpiWordsVal_, &kpiWordsSub_));
    return wrap;
}

QWidget* AdminConsolePage::createUsersTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    // 筛选工具栏
    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);
    userSearchInput_ = new QLineEdit(page);
    userSearchInput_->setPlaceholderText(QStringLiteral("🔍 按 UID / 用户名 / 兴趣标签搜索用户..."));
    userSearchInput_->setClearButtonEnabled(true);
    userSearchInput_->setMinimumHeight(34);
    connect(userSearchInput_, &QLineEdit::returnPressed, this, [this]() { refreshUsers(true); });

    userStatusCombo_ = new QComboBox(page);
    userStatusCombo_->setMinimumHeight(34);
    userStatusCombo_->addItem(QStringLiteral("全部状态"), QStringLiteral("all"));
    userStatusCombo_->addItem(QStringLiteral("正常 (active)"), QStringLiteral("active"));
    userStatusCombo_->addItem(QStringLiteral("已禁言 (muted)"), QStringLiteral("muted"));
    userStatusCombo_->addItem(QStringLiteral("已封禁 (banned)"), QStringLiteral("banned"));
    connect(userStatusCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshUsers(false); });

    userRoleCombo_ = new QComboBox(page);
    userRoleCombo_->setMinimumHeight(34);
    userRoleCombo_->addItem(QStringLiteral("全部角色"), QStringLiteral("all"));
    userRoleCombo_->addItem(QStringLiteral("管理员"), QStringLiteral("admin"));
    userRoleCombo_->addItem(QStringLiteral("普通用户"), QStringLiteral("user"));
    connect(userRoleCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshUsers(false); });

    auto* searchBtn = new QPushButton(QStringLiteral("查询"), page);
    searchBtn->setMinimumHeight(34);
    searchBtn->setCursor(Qt::PointingHandCursor);
    connect(searchBtn, &QPushButton::clicked, this, [this]() { refreshUsers(true); });

    filterRow->addWidget(userSearchInput_, 1);
    filterRow->addWidget(userStatusCombo_);
    filterRow->addWidget(userRoleCombo_);
    filterRow->addWidget(searchBtn);
    layout->addLayout(filterRow);

    usersTable_ = new QTableWidget(0, 8, page);
    usersTable_->setHorizontalHeaderLabels({
        QStringLiteral("UID"), QStringLiteral("用户名"), QStringLiteral("角色"),
        QStringLiteral("账号状态"), QStringLiteral("封禁/禁言原因与期限"),
        QStringLiteral("兴趣标签"), QStringLiteral("收藏 / 足迹"), QStringLiteral("游记 / 评论")
    });
    configureCleanTable(usersTable_);
    usersTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    usersTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    usersTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(7, QHeaderView::ResizeToContents);
    connect(usersTable_, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) { onInspectUser(); });
    layout->addWidget(usersTable_, 1);

    // 底部操作按钮条
    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);

    auto* inspectBtn = new QPushButton(QStringLiteral("🔍 读取完整用户数据"), page);
    inspectBtn->setCursor(Qt::PointingHandCursor);
    connect(inspectBtn, &QPushButton::clicked, this, &AdminConsolePage::onInspectUser);

    auto* banBtn = new QPushButton(QStringLiteral("🚫 封禁 / 禁言账号"), page);
    banBtn->setCursor(Qt::PointingHandCursor);
    banBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#DC2626; color:#FFFFFF; border:none; border-radius:8px; "
        "padding:7px 14px; font-weight:700; }"
        "QPushButton:hover { background:#B91C1C; }"));
    connect(banBtn, &QPushButton::clicked, this, &AdminConsolePage::onBanUser);

    auto* unbanBtn = new QPushButton(QStringLiteral("✅ 解除封禁/禁言"), page);
    unbanBtn->setProperty("role", "accent");
    unbanBtn->setCursor(Qt::PointingHandCursor);
    connect(unbanBtn, &QPushButton::clicked, this, &AdminConsolePage::onUnbanUser);

    auto* roleBtn = new QPushButton(QStringLiteral("👑 切换管理员"), page);
    roleBtn->setProperty("role", "secondary");
    roleBtn->setCursor(Qt::PointingHandCursor);
    connect(roleBtn, &QPushButton::clicked, this, &AdminConsolePage::onToggleUserRole);

    auto* pwdBtn = new QPushButton(QStringLiteral("🔑 重置密码"), page);
    pwdBtn->setProperty("role", "secondary");
    pwdBtn->setCursor(Qt::PointingHandCursor);
    connect(pwdBtn, &QPushButton::clicked, this, &AdminConsolePage::onResetUserPassword);

    auto* delBtn = new QPushButton(QStringLiteral("🗑 删除账号"), page);
    delBtn->setProperty("role", "secondary");
    delBtn->setCursor(Qt::PointingHandCursor);
    connect(delBtn, &QPushButton::clicked, this, &AdminConsolePage::onDeleteUser);

    actRow->addWidget(inspectBtn);
    actRow->addWidget(banBtn);
    actRow->addWidget(unbanBtn);
    actRow->addStretch(1);
    actRow->addWidget(roleBtn);
    actRow->addWidget(pwdBtn);
    actRow->addWidget(delBtn);
    layout->addLayout(actRow);
    return page;
}

QWidget* AdminConsolePage::createCommentsTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);
    commentSearchInput_ = new QLineEdit(page);
    commentSearchInput_->setPlaceholderText(QStringLiteral("🔍 按评论正文、作者或游记标题搜索..."));
    commentSearchInput_->setClearButtonEnabled(true);
    commentSearchInput_->setMinimumHeight(34);
    connect(commentSearchInput_, &QLineEdit::returnPressed, this,
            [this]() { refreshComments(true); });

    commentStatusCombo_ = new QComboBox(page);
    commentStatusCombo_->setMinimumHeight(34);
    commentStatusCombo_->addItem(QStringLiteral("全部评论"), QStringLiteral("all"));
    commentStatusCombo_->addItem(QStringLiteral("正常展示 (normal)"), QStringLiteral("normal"));
    commentStatusCombo_->addItem(QStringLiteral("已封禁屏蔽 (hidden)"), QStringLiteral("hidden"));
    connect(commentStatusCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshComments(false); });

    auto* searchBtn = new QPushButton(QStringLiteral("查询"), page);
    searchBtn->setMinimumHeight(34);
    searchBtn->setCursor(Qt::PointingHandCursor);
    connect(searchBtn, &QPushButton::clicked, this, [this]() { refreshComments(true); });

    auto* scanPreviewBtn = new QPushButton(QStringLiteral("🔍 扫描全站违禁词"), page);
    scanPreviewBtn->setProperty("role", "secondary");
    scanPreviewBtn->setMinimumHeight(34);
    scanPreviewBtn->setCursor(Qt::PointingHandCursor);
    connect(scanPreviewBtn, &QPushButton::clicked, this,
            [this]() { onScanComments(QStringLiteral("preview")); });

    auto* scanHideBtn = new QPushButton(QStringLiteral("🛡 一键屏蔽违规评论"), page);
    scanHideBtn->setMinimumHeight(34);
    scanHideBtn->setCursor(Qt::PointingHandCursor);
    scanHideBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#D97706; color:#FFFFFF; border:none; border-radius:8px; "
        "padding:0px 13px; font-weight:700; }"
        "QPushButton:hover { background:#B45309; }"));
    connect(scanHideBtn, &QPushButton::clicked, this,
            [this]() { onScanComments(QStringLiteral("hide")); });

    filterRow->addWidget(commentSearchInput_, 1);
    filterRow->addWidget(commentStatusCombo_);
    filterRow->addWidget(searchBtn);
    filterRow->addWidget(scanPreviewBtn);
    filterRow->addWidget(scanHideBtn);
    layout->addLayout(filterRow);

    commentsTable_ = new QTableWidget(0, 7, page);
    commentsTable_->setHorizontalHeaderLabels({
        QStringLiteral("ID"), QStringLiteral("所属游记"), QStringLiteral("评论作者"),
        QStringLiteral("评论正文（管理员可见原文）"), QStringLiteral("违禁词命中"),
        QStringLiteral("评分 / 互动"), QStringLiteral("状态与处理原因")
    });
    configureCleanTable(commentsTable_);
    commentsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    commentsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    commentsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    commentsTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    commentsTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    commentsTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    commentsTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::ResizeToContents);
    layout->addWidget(commentsTable_, 1);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);

    auto* hideBtn = new QPushButton(QStringLiteral("🚫 封禁屏蔽该评论"), page);
    hideBtn->setCursor(Qt::PointingHandCursor);
    hideBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#D97706; color:#FFFFFF; border:none; border-radius:8px; "
        "padding:7px 14px; font-weight:700; }"
        "QPushButton:hover { background:#B45309; }"));
    connect(hideBtn, &QPushButton::clicked, this, &AdminConsolePage::onHideComment);

    auto* restoreBtn = new QPushButton(QStringLiteral("✅ 恢复展示"), page);
    restoreBtn->setProperty("role", "accent");
    restoreBtn->setCursor(Qt::PointingHandCursor);
    connect(restoreBtn, &QPushButton::clicked, this, &AdminConsolePage::onRestoreComment);

    auto* delBtn = new QPushButton(QStringLiteral("🗑 彻底删除评论"), page);
    delBtn->setCursor(Qt::PointingHandCursor);
    delBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#DC2626; color:#FFFFFF; border:none; border-radius:8px; "
        "padding:7px 14px; font-weight:700; }"
        "QPushButton:hover { background:#B91C1C; }"));
    connect(delBtn, &QPushButton::clicked, this, &AdminConsolePage::onDeleteComment);

    auto* banAuthorBtn = new QPushButton(QStringLiteral("🔒 封禁/禁言作者"), page);
    banAuthorBtn->setProperty("role", "secondary");
    banAuthorBtn->setCursor(Qt::PointingHandCursor);
    connect(banAuthorBtn, &QPushButton::clicked, this, &AdminConsolePage::onBanCommentAuthor);

    actRow->addWidget(hideBtn);
    actRow->addWidget(restoreBtn);
    actRow->addWidget(delBtn);
    actRow->addStretch(1);
    actRow->addWidget(banAuthorBtn);
    layout->addLayout(actRow);
    return page;
}

QWidget* AdminConsolePage::createBannedWordsTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    // 新增违禁词区
    auto* addCard = new QFrame(page);
    addCard->setObjectName(QStringLiteral("WordAddCard"));
    addCard->setStyleSheet(QStringLiteral(
        "QFrame#WordAddCard { background:#F8FAFC; border:1px solid #E2E8F0; border-radius:10px; }"));
    auto* addRow = new QHBoxLayout(addCard);
    addRow->setContentsMargins(12, 10, 12, 10);
    addRow->setSpacing(8);

    wordAddInput_ = new QLineEdit(addCard);
    wordAddInput_->setPlaceholderText(QStringLiteral("输入违禁词（支持逗号批量添加，如：刷单,代购微信,黑导游）..."));
    wordAddInput_->setMinimumHeight(34);
    connect(wordAddInput_, &QLineEdit::returnPressed, this, &AdminConsolePage::onAddBannedWords);

    wordModeCombo_ = new QComboBox(addCard);
    wordModeCombo_->setMinimumHeight(34);
    wordModeCombo_->addItem(QStringLiteral("禁止发布 (block)"), QStringLiteral("block"));
    wordModeCombo_->addItem(QStringLiteral("自动打码 *** (mask)"), QStringLiteral("mask"));

    wordCategoryCombo_ = new QComboBox(addCard);
    wordCategoryCombo_->setMinimumHeight(34);
    wordCategoryCombo_->addItems({
        QStringLiteral("广告引流"), QStringLiteral("诈骗风险"), QStringLiteral("违法违规"),
        QStringLiteral("辱骂攻击"), QStringLiteral("刷屏灌水"), QStringLiteral("自定义")
    });

    auto* addBtn = new QPushButton(QStringLiteral("➕ 添加违禁词"), addCard);
    addBtn->setMinimumHeight(34);
    addBtn->setCursor(Qt::PointingHandCursor);
    connect(addBtn, &QPushButton::clicked, this, &AdminConsolePage::onAddBannedWords);

    addRow->addWidget(wordAddInput_, 1);
    addRow->addWidget(wordModeCombo_);
    addRow->addWidget(wordCategoryCombo_);
    addRow->addWidget(addBtn);
    layout->addWidget(addCard);

    // 实时规则检测模拟器
    auto* testCard = new QFrame(page);
    testCard->setObjectName(QStringLiteral("WordTestCard"));
    testCard->setStyleSheet(QStringLiteral(
        "QFrame#WordTestCard { background:#FFFFFF; border:1px dashed #CBD5E1; border-radius:10px; }"));
    auto* testVBox = new QVBoxLayout(testCard);
    testVBox->setContentsMargins(12, 9, 12, 9);
    testVBox->setSpacing(6);

    auto* testRow = new QHBoxLayout();
    testRow->setSpacing(8);
    wordTestInput_ = new QLineEdit(testCard);
    wordTestInput_->setPlaceholderText(
        QStringLiteral("🧪 违禁词规则实时测试：输入模拟评论（支持测试大小写与插空格绕过，如「加 微 信 买票」）..."));
    wordTestInput_->setMinimumHeight(32);
    connect(wordTestInput_, &QLineEdit::returnPressed, this, &AdminConsolePage::onTestModeration);

    auto* testBtn = new QPushButton(QStringLiteral("实时检测"), testCard);
    testBtn->setProperty("role", "secondary");
    testBtn->setMinimumHeight(32);
    testBtn->setCursor(Qt::PointingHandCursor);
    connect(testBtn, &QPushButton::clicked, this, &AdminConsolePage::onTestModeration);
    testRow->addWidget(wordTestInput_, 1);
    testRow->addWidget(testBtn);

    wordTestResult_ = new QLabel(QStringLiteral("提示：用户发表评论或游记时，服务端将按以下词库自动拦截或替换为 ***。"), testCard);
    wordTestResult_->setWordWrap(true);
    wordTestResult_->setStyleSheet(QStringLiteral("font-size:12px; color:#64748B; background:transparent;"));
    testVBox->addLayout(testRow);
    testVBox->addWidget(wordTestResult_);
    layout->addWidget(testCard);

    wordsTable_ = new QTableWidget(0, 7, page);
    wordsTable_->setHorizontalHeaderLabels({
        QStringLiteral("ID"), QStringLiteral("违禁词"), QStringLiteral("处理策略"),
        QStringLiteral("分类"), QStringLiteral("累计命中"), QStringLiteral("添加人"),
        QStringLiteral("创建时间")
    });
    configureCleanTable(wordsTable_);
    wordsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    wordsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    wordsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    wordsTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    wordsTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    wordsTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    wordsTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::ResizeToContents);
    layout->addWidget(wordsTable_, 1);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);
    auto* toggleBtn = new QPushButton(QStringLiteral("🔄 切换 拦截/打码 策略"), page);
    toggleBtn->setProperty("role", "secondary");
    toggleBtn->setCursor(Qt::PointingHandCursor);
    connect(toggleBtn, &QPushButton::clicked, this, &AdminConsolePage::onToggleWordMode);

    auto* delBtn = new QPushButton(QStringLiteral("🗑 删除选中违禁词"), page);
    delBtn->setCursor(Qt::PointingHandCursor);
    delBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#DC2626; color:#FFFFFF; border:none; border-radius:8px; "
        "padding:7px 14px; font-weight:700; }"
        "QPushButton:hover { background:#B91C1C; }"));
    connect(delBtn, &QPushButton::clicked, this, &AdminConsolePage::onDeleteBannedWord);

    actRow->addWidget(toggleBtn);
    actRow->addWidget(delBtn);
    actRow->addStretch(1);
    layout->addLayout(actRow);
    return page;
}

QWidget* AdminConsolePage::createLogsTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    logActionCombo_ = new QComboBox(page);
    logActionCombo_->setMinimumHeight(34);
    logActionCombo_->addItem(QStringLiteral("全部操作类型"), QString());
    logActionCombo_->addItem(QStringLiteral("封禁账号 (ban_user)"), QStringLiteral("ban_user"));
    logActionCombo_->addItem(QStringLiteral("禁言账号 (mute_user)"), QStringLiteral("mute_user"));
    logActionCombo_->addItem(QStringLiteral("解封账号 (unban_user)"), QStringLiteral("unban_user"));
    logActionCombo_->addItem(QStringLiteral("屏蔽评论 (hide_comment)"), QStringLiteral("hide_comment"));
    logActionCombo_->addItem(QStringLiteral("删除评论 (delete_comment)"), QStringLiteral("delete_comment"));
    logActionCombo_->addItem(QStringLiteral("违禁词操作 (add_banned_word)"), QStringLiteral("add_banned_word"));
    logActionCombo_->addItem(QStringLiteral("管理员登录 (admin_login)"), QStringLiteral("admin_login"));
    connect(logActionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshLogs(); });

    auto* refreshBtn = new QPushButton(QStringLiteral("刷新日志"), page);
    refreshBtn->setProperty("role", "secondary");
    refreshBtn->setMinimumHeight(34);
    refreshBtn->setCursor(Qt::PointingHandCursor);
    connect(refreshBtn, &QPushButton::clicked, this, &AdminConsolePage::refreshLogs);

    topRow->addWidget(new QLabel(QStringLiteral("操作筛选："), page));
    topRow->addWidget(logActionCombo_);
    topRow->addWidget(refreshBtn);
    topRow->addStretch(1);
    layout->addLayout(topRow);

    logsTable_ = new QTableWidget(0, 5, page);
    logsTable_->setHorizontalHeaderLabels({
        QStringLiteral("操作时间"), QStringLiteral("管理员"), QStringLiteral("动作"),
        QStringLiteral("目标对象"), QStringLiteral("详细记录")
    });
    configureCleanTable(logsTable_);
    logsTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    logsTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    logsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    logsTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    logsTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    layout->addWidget(logsTable_, 1);
    return page;
}

bool AdminConsolePage::ensureAdminRemote(travel::net::RemoteStore** outStore, QString* outErr) const {
    if (session_ == nullptr || !session_->isLoggedIn() || !session_->isAdmin()) {
        if (outErr != nullptr) *outErr = QStringLiteral("请先使用管理员账号登录（默认 admin / admin123456）");
        return false;
    }
    if (!session_->isRemoteBacked() || session_->remoteStore() == nullptr) {
        if (outErr != nullptr) *outErr = QStringLiteral("当前处于离线本地模式，管理后台需要连接后端服务器（server.py）");
        return false;
    }
    auto* store = session_->remoteStore();
    if (store->tokenFor(session_->currentUid()).isEmpty()) {
        if (outErr != nullptr) *outErr = QStringLiteral("管理员服务端令牌无效，请重新登录");
        return false;
    }
    store->setSessionUid(session_->currentUid());
    if (outStore != nullptr) *outStore = store;
    return true;
}

QString AdminConsolePage::formatPoiName(int poiUid) const {
    if (catalog_ != nullptr) {
        if (const ts::PoiCandidate* poi = catalog_->byUid(poiUid)) {
            return QStringLiteral("%1（%2）")
                .arg(QString::fromStdString(poi->name), QString::fromStdString(poi->region));
        }
    }
    return QStringLiteral("景点 #%1").arg(poiUid);
}

QString AdminConsolePage::formatTimestamp(qint64 epoch) const {
    if (epoch <= 0) return QStringLiteral("—");
    return QDateTime::fromSecsSinceEpoch(epoch).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString AdminConsolePage::formatBanDetail(const QString& status, const QString& reason,
                                          qint64 banUntil) const {
    if (status == QLatin1String("active") || status.isEmpty()) return QStringLiteral("正常");
    const QString untilStr =
        banUntil > 0 ? QStringLiteral("至 %1").arg(formatTimestamp(banUntil))
                     : QStringLiteral("永久");
    if (reason.isEmpty()) return untilStr;
    return QStringLiteral("%1 · %2").arg(reason, untilStr);
}

void AdminConsolePage::switchSubTab(int index) {
    if (tabs_ != nullptr && index >= 0 && index < tabs_->count()) {
        tabs_->setCurrentIndex(index);
    }
}

void AdminConsolePage::openWebAdmin() {
    onOpenWebAdmin();
}

void AdminConsolePage::refreshAll() {
    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureAdminRemote(&store, &err)) {
        if (guardDesc_ != nullptr) guardDesc_->setText(err);
        if (rootStack_ != nullptr) rootStack_->setCurrentIndex(0);
        return;
    }

    if (rootStack_ != nullptr) rootStack_->setCurrentIndex(1);
    const ts::UserRecord* me = session_->currentUser();
    const QString adminName = me ? QString::fromStdString(me->name) : QStringLiteral("admin");
    headerSub_->setText(QStringLiteral("当前管理员：%1（UID #%2） · 后端接口：%3")
                            .arg(adminName)
                            .arg(session_->currentUid())
                            .arg(store->config().baseUrl));
    serverStatusPill_->setText(QStringLiteral("● 在线 · %1").arg(store->config().baseUrl));

    travel::net::SyncVersionInfo ver;
    if (store->fetchSyncVersion(&ver)) {
        lastUsersRev_ = ver.usersRev;
        lastCommentsRev_ = ver.commentsRev;
        lastDiariesRev_ = ver.diariesRev;
        lastWordsRev_ = ver.bannedWordsRev;
    }

    refreshDashboard();
    refreshUsers();
    refreshDiaries();
    refreshComments();
    refreshBannedWords();
    refreshLogs();
}

QWidget* AdminConsolePage::createDiariesTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);
    diarySearchInput_ = new QLineEdit(page);
    diarySearchInput_->setPlaceholderText(QStringLiteral("按 ID、标题、目的地或作者搜索游记..."));
    diarySearchInput_->setClearButtonEnabled(true);
    diarySearchInput_->setMinimumHeight(34);

    auto* searchBtn = new QPushButton(QStringLiteral("查询"), page);
    searchBtn->setMinimumHeight(34);
    searchBtn->setCursor(Qt::PointingHandCursor);
    auto* refreshBtn = new QPushButton(QStringLiteral("刷新"), page);
    refreshBtn->setProperty("role", "secondary");
    refreshBtn->setMinimumHeight(34);
    refreshBtn->setCursor(Qt::PointingHandCursor);

    filterRow->addWidget(diarySearchInput_, 1);
    filterRow->addWidget(searchBtn);
    filterRow->addWidget(refreshBtn);
    layout->addLayout(filterRow);

    diariesTable_ = new QTableWidget(page);
    diariesTable_->setColumnCount(7);
    diariesTable_->setHorizontalHeaderLabels({
        QStringLiteral("ID"), QStringLiteral("游记标题"), QStringLiteral("作者"),
        QStringLiteral("目的地"), QStringLiteral("热度(浏览)"),
        QStringLiteral("评分 / 人数"), QStringLiteral("评论(已屏蔽)")
    });
    diariesTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    diariesTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    diariesTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    diariesTable_->setAlternatingRowColors(true);
    diariesTable_->verticalHeader()->setVisible(false);
    diariesTable_->verticalHeader()->setDefaultSectionSize(36);
    diariesTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    diariesTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    diariesTable_->setColumnWidth(0, 56);
    diariesTable_->setColumnWidth(2, 110);
    diariesTable_->setColumnWidth(3, 120);
    diariesTable_->setColumnWidth(4, 96);
    diariesTable_->setColumnWidth(5, 110);
    diariesTable_->setColumnWidth(6, 110);
    layout->addWidget(diariesTable_, 1);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);
    auto* tipLbl = new QLabel(QStringLiteral("提示：删除游记会一并清除其关联评论并写入审计日志。"), page);
    tipLbl->setStyleSheet(QStringLiteral("color:#64748B; font-size:12px;"));
    auto* delBtn = new QPushButton(QStringLiteral("彻底删除选中游记"), page);
    delBtn->setCursor(Qt::PointingHandCursor);
    delBtn->setMinimumHeight(34);
    delBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#DC2626; color:#FFFFFF; border:none; border-radius:8px;"
        "padding:0 16px; font-weight:700; }"
        "QPushButton:hover { background:#B91C1C; }"));
    actRow->addWidget(tipLbl, 1);
    actRow->addWidget(delBtn);
    layout->addLayout(actRow);

    connect(diarySearchInput_, &QLineEdit::returnPressed, this, [this]() { refreshDiaries(true); });
    connect(searchBtn, &QPushButton::clicked, this, [this]() { refreshDiaries(true); });
    connect(refreshBtn, &QPushButton::clicked, this, [this]() { refreshDiaries(true); });
    connect(delBtn, &QPushButton::clicked, this, &AdminConsolePage::onDeleteDiary);
    return page;
}

void AdminConsolePage::refreshDiaries(bool interactive) {
    if (diariesTable_ == nullptr) return;
    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureAdminRemote(&store, &err)) {
        if (interactive) QMessageBox::warning(this, QStringLiteral("权限不足"), err);
        return;
    }
    const QString q = diarySearchInput_ ? diarySearchInput_->text().trimmed() : QString();
    QVector<travel::net::AdminDiaryItem> items;
    if (!store->adminListDiaries(&items, q, &err)) {
        if (interactive) QMessageBox::warning(this, QStringLiteral("加载游记失败"), err);
        return;
    }
    cachedDiaries_ = items;
    diariesTable_->setRowCount(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const auto& d = items[i];
        diariesTable_->setItem(i, 0, new QTableWidgetItem(QString::number(d.id)));
        diariesTable_->setItem(i, 1, new QTableWidgetItem(d.title));
        diariesTable_->setItem(i, 2, new QTableWidgetItem(d.authorName));
        diariesTable_->setItem(i, 3, new QTableWidgetItem(d.destination));
        diariesTable_->setItem(i, 4, new QTableWidgetItem(QString::number(d.views)));
        diariesTable_->setItem(
            i, 5,
            new QTableWidgetItem(
                QStringLiteral("%1 / %2人").arg(d.avgRating, 0, 'f', 1).arg(d.ratingCount)));
        diariesTable_->setItem(
            i, 6,
            new QTableWidgetItem(
                QStringLiteral("%1 (%2)").arg(d.commentCount).arg(d.hiddenCommentCount)));
    }
}

void AdminConsolePage::onDeleteDiary() {
    if (diariesTable_ == nullptr) return;
    const int row = diariesTable_->currentRow();
    if (row < 0 || row >= cachedDiaries_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选中一篇游记。"));
        return;
    }
    const auto& target = cachedDiaries_[row];
    const auto ans = QMessageBox::question(
        this, QStringLiteral("确认删除游记"),
        QStringLiteral("确定要永久删除游记 #%1「%2」（作者：%3）及其全部评论吗？")
            .arg(target.id)
            .arg(target.title)
            .arg(target.authorName));
    if (ans != QMessageBox::Yes) return;

    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureAdminRemote(&store, &err)) {
        QMessageBox::warning(this, QStringLiteral("权限不足"), err);
        return;
    }
    if (!store->adminDeleteDiary(target.id, &err)) {
        QMessageBox::warning(this, QStringLiteral("删除失败"), err);
        return;
    }
    refreshDashboard();
    refreshDiaries(false);
    refreshComments(false);
    refreshLogs();
    emit diariesChanged();
}

void AdminConsolePage::refreshDashboard() {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    travel::net::AdminDashboardSummary s;
    QString err;
    if (!store->adminDashboard(&s, &err)) {
        serverStatusPill_->setText(QStringLiteral("⚠ 读取失败"));
        return;
    }
    kpiUsersVal_->setText(QString::number(s.totalUsers));
    kpiUsersSub_->setText(QStringLiteral("活跃 %1 · 管理员 %2").arg(s.activeUsers).arg(s.adminUsers));
    kpiBanVal_->setText(QString::number(s.bannedUsers + s.mutedUsers));
    kpiBanSub_->setText(QStringLiteral("封禁 %1 · 禁言 %2").arg(s.bannedUsers).arg(s.mutedUsers));
    kpiCommentsVal_->setText(QString::number(s.totalComments));
    kpiCommentsSub_->setText(QStringLiteral("游记 %1 篇 · 已屏蔽评论 %2 条").arg(s.totalDiaries).arg(s.hiddenComments));
    kpiWordsVal_->setText(QString::number(s.bannedWordsCount));
    kpiWordsSub_->setText(QStringLiteral("累计拦截/打码 %1 次").arg(s.bannedWordHits));
}

void AdminConsolePage::refreshUsers(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    QString err;
    QVector<travel::net::RemoteUserSummary> users;
    if (!store->adminListUsers(&users,
                               userSearchInput_->text(),
                               userStatusCombo_->currentData().toString(),
                               userRoleCombo_->currentData().toString(),
                               &err)) {
        serverStatusPill_->setText(QStringLiteral("⚠ 读取用户失败"));
        serverStatusPill_->setToolTip(err);
        if (interactive) QMessageBox::warning(this, QStringLiteral("加载失败"), err);
        return;
    }
    cachedUsers_ = users;
    usersTable_->setRowCount(users.size());
    for (int i = 0; i < users.size(); ++i) {
        const auto& u = users[i];
        usersTable_->setItem(i, 0, makeItem(QString::number(u.uid)));
        usersTable_->setItem(i, 1, makeItem(u.name, QColor(QStringLiteral("#0F172A")), true));

        const bool isAdmin = (u.role == QLatin1String("admin"));
        usersTable_->setItem(
            i, 2,
            makeItem(isAdmin ? QStringLiteral("👑 管理员") : QStringLiteral("普通用户"),
                     isAdmin ? QColor(QStringLiteral("#7C3AED")) : QColor(QStringLiteral("#475569")),
                     isAdmin));

        QString stText = QStringLiteral("● 正常");
        QColor stColor(QStringLiteral("#059669"));
        if (u.status == QLatin1String("banned")) {
            stText = QStringLiteral("🚫 已封禁");
            stColor = QColor(QStringLiteral("#DC2626"));
        } else if (u.status == QLatin1String("muted")) {
            stText = QStringLiteral("🔇 已禁言");
            stColor = QColor(QStringLiteral("#D97706"));
        }
        usersTable_->setItem(i, 3, makeItem(stText, stColor, true));
        usersTable_->setItem(i, 4, makeItem(formatBanDetail(u.status, u.banReason, u.banUntil)));
        usersTable_->setItem(i, 5, makeItem(u.interests.isEmpty() ? QStringLiteral("—")
                                                                  : u.interests.join(QStringLiteral("、"))));
        usersTable_->setItem(i, 6, makeItem(QStringLiteral("❤ %1  ·  👣 %2")
                                                .arg(u.favoriteCount)
                                                .arg(u.historyCount)));
        usersTable_->setItem(i, 7, makeItem(QStringLiteral("📝 %1  ·  💬 %2")
                                                .arg(u.diaryCount)
                                                .arg(u.commentCount)));
    }
}

void AdminConsolePage::refreshComments(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    QString err;
    QVector<travel::net::AdminCommentItem> list;
    if (!store->adminListComments(&list,
                                  commentSearchInput_->text(),
                                  commentStatusCombo_->currentData().toString(),
                                  0, &err)) {
        serverStatusPill_->setText(QStringLiteral("⚠ 读取评论失败"));
        serverStatusPill_->setToolTip(err);
        if (interactive) QMessageBox::warning(this, QStringLiteral("加载评论失败"), err);
        return;
    }
    cachedComments_ = list;
    commentsTable_->setRowCount(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const auto& c = list[i];
        commentsTable_->setItem(i, 0, makeItem(QStringLiteral("#%1").arg(c.id)));
        commentsTable_->setItem(i, 1, makeItem(c.diaryTitle));

        QString authorLabel = c.author;
        if (c.authorStatus == QLatin1String("banned")) authorLabel += QStringLiteral(" [已封禁]");
        else if (c.authorStatus == QLatin1String("muted")) authorLabel += QStringLiteral(" [已禁言]");
        commentsTable_->setItem(i, 2, makeItem(authorLabel));

        const QString prefix = c.parentId > 0 ? QStringLiteral("[回复] ") : QString();
        commentsTable_->setItem(i, 3, makeItem(prefix + c.content));

        if (!c.matchedBannedWords.isEmpty()) {
            commentsTable_->setItem(
                i, 4,
                makeItem(QStringLiteral("⚠ ") + c.matchedBannedWords.join(QStringLiteral("、")),
                         QColor(QStringLiteral("#DC2626")), true));
        } else {
            commentsTable_->setItem(i, 4, makeItem(QStringLiteral("通过"), QColor(QStringLiteral("#059669"))));
        }

        const QString scoreText = c.parentId > 0
                                      ? QStringLiteral("👍%1 👎%2").arg(c.likes).arg(c.dislikes)
                                      : QStringLiteral("★%1 · 👍%2 👎%3")
                                            .arg(c.rating, 0, 'f', 1)
                                            .arg(c.likes)
                                            .arg(c.dislikes);
        commentsTable_->setItem(i, 5, makeItem(scoreText));

        const bool hidden = (c.status == QLatin1String("hidden"));
        const QString stLabel =
            hidden ? (c.moderationReason.isEmpty()
                          ? QStringLiteral("🚫 已屏蔽")
                          : QStringLiteral("🚫 已屏蔽（%1）").arg(c.moderationReason))
                   : QStringLiteral("● 正常");
        commentsTable_->setItem(
            i, 6,
            makeItem(stLabel,
                     hidden ? QColor(QStringLiteral("#DC2626")) : QColor(QStringLiteral("#059669")),
                     hidden));
    }
}

void AdminConsolePage::refreshBannedWords(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    QString err;
    QVector<travel::net::AdminBannedWord> list;
    if (!store->adminListBannedWords(&list, &err)) {
        serverStatusPill_->setText(QStringLiteral("⚠ 读取违禁词失败"));
        serverStatusPill_->setToolTip(err);
        if (interactive) QMessageBox::warning(this, QStringLiteral("加载违禁词失败"), err);
        return;
    }
    cachedWords_ = list;
    wordsTable_->setRowCount(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const auto& w = list[i];
        wordsTable_->setItem(i, 0, makeItem(QStringLiteral("#%1").arg(w.id)));
        wordsTable_->setItem(i, 1, makeItem(w.word, QColor(QStringLiteral("#0F172A")), true));
        const bool isBlock = (w.mode == QLatin1String("block"));
        wordsTable_->setItem(
            i, 2,
            makeItem(isBlock ? QStringLiteral("🚫 禁止发布 (block)") : QStringLiteral("✦ 打码 *** (mask)"),
                     isBlock ? QColor(QStringLiteral("#DC2626")) : QColor(QStringLiteral("#D97706")),
                     true));
        wordsTable_->setItem(i, 3, makeItem(w.category));
        wordsTable_->setItem(i, 4, makeItem(QStringLiteral("%1 次").arg(w.hitCount)));
        wordsTable_->setItem(i, 5, makeItem(w.createdBy));
        wordsTable_->setItem(i, 6, makeItem(formatTimestamp(w.createdAt)));
    }
}

void AdminConsolePage::refreshLogs() {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    QString err;
    QVector<travel::net::AdminAuditLogItem> list;
    if (!store->adminListLogs(&list, 120, logActionCombo_->currentData().toString(), &err)) {
        return;
    }
    cachedLogs_ = list;
    logsTable_->setRowCount(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const auto& l = list[i];
        logsTable_->setItem(i, 0, makeItem(formatTimestamp(l.createdAt)));
        logsTable_->setItem(i, 1, makeItem(l.adminName, QColor(QStringLiteral("#1E3A8A")), true));
        logsTable_->setItem(i, 2, makeItem(actionLabelZh(l.action)));
        logsTable_->setItem(i, 3, makeItem(QStringLiteral("%1 #%2").arg(l.targetType, l.targetId)));
        logsTable_->setItem(i, 4, makeItem(l.detail));
    }
}

// ---------------------------------------------------------------------------
// 用户数据深度读取 & 封禁管理
// ---------------------------------------------------------------------------
void AdminConsolePage::onInspectUser() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先在表格中选择一名用户。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;

    travel::net::AdminUserDetail detail;
    QString err;
    if (!store->adminFetchUserDetail(cachedUsers_[row].uid, &detail, &err)) {
        QMessageBox::warning(this, QStringLiteral("读取失败"), err);
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("用户完整数据档案 · %1（UID #%2）")
                           .arg(detail.profile.name)
                           .arg(detail.profile.uid));
    dlg.resize(760, 620);

    auto* vbox = new QVBoxLayout(&dlg);
    auto* browser = new QTextBrowser(&dlg);
    browser->setOpenExternalLinks(false);

    QString favHtml;
    if (detail.profile.favorites.isEmpty()) {
        favHtml = QStringLiteral("<span style='color:#94a3b8;'>暂无收藏景点</span>");
    } else {
        for (int pid : detail.profile.favorites) {
            favHtml += QStringLiteral("<span style='background:#eff6ff;color:#1d4ed8;padding:2px 8px;"
                                      "border-radius:8px;'>★ %1</span>&nbsp;")
                           .arg(formatPoiName(pid).toHtmlEscaped());
        }
    }

    QString histHtml;
    if (detail.profile.history.isEmpty()) {
        histHtml = QStringLiteral("<span style='color:#94a3b8;'>暂无浏览足迹</span>");
    } else {
        for (int pid : detail.profile.history) {
            histHtml += QStringLiteral("<span style='background:#f1f5f9;color:#334155;padding:2px 8px;"
                                       "border-radius:8px;'>👣 %1</span>&nbsp;")
                            .arg(formatPoiName(pid).toHtmlEscaped());
        }
    }

    QString diaryRows;
    if (detail.diaries.isEmpty()) {
        diaryRows = QStringLiteral("<tr><td colspan='4' style='color:#94a3b8;'>该用户尚未发布游记</td></tr>");
    } else {
        for (const auto& d : detail.diaries) {
            diaryRows += QStringLiteral("<tr><td>#%1</td><td><b>%2</b></td><td>%3</td><td>🔥 %4 · ★ %5</td></tr>")
                             .arg(d.id)
                             .arg(d.title.toHtmlEscaped())
                             .arg(d.destination.toHtmlEscaped())
                             .arg(d.views)
                             .arg(d.avgRating, 0, 'f', 2);
        }
    }

    QString commRows;
    if (detail.comments.isEmpty()) {
        commRows = QStringLiteral("<tr><td colspan='4' style='color:#94a3b8;'>该用户暂无评论记录</td></tr>");
    } else {
        for (const auto& c : detail.comments) {
            const QString stBadge =
                c.status == QLatin1String("hidden")
                    ? QStringLiteral("<b style='color:#dc2626;'>已屏蔽</b>")
                    : QStringLiteral("<span style='color:#059669;'>正常</span>");
            commRows += QStringLiteral("<tr><td>#%1</td><td>%2</td><td>%3</td><td>%4</td></tr>")
                            .arg(c.id)
                            .arg(c.diaryTitle.toHtmlEscaped())
                            .arg(c.content.toHtmlEscaped())
                            .arg(stBadge);
        }
    }

    const QString html = QStringLiteral(
        "<div style='font-family:Microsoft YaHei UI;color:#1e293b;'>"
        "<table width='100%' cellspacing='0' cellpadding='10' bgcolor='#0f172a'>"
        "<tr><td><span style='font-size:16px;font-weight:bold;color:#ffffff;'>%1（UID #%2）</span><br/>"
        "<span style='font-size:12px;color:#cbd5e1;'>角色：%3 · 状态：%4 · 注册：%5 · 最近登录：%6</span>"
        "</td></tr></table>"
        "<h4 style='margin:12px 0 6px;'>🏷 兴趣画像标签</h4><p>%7</p>"
        "<h4 style='margin:12px 0 6px;'>❤ 收藏景点（%8）</h4><p>%9</p>"
        "<h4 style='margin:12px 0 6px;'>👣 最近浏览足迹（%10）</h4><p>%11</p>"
        "<h4 style='margin:12px 0 6px;'>📝 发布的旅游游记（%12）</h4>"
        "<table width='100%' cellspacing='0' cellpadding='6' border='1' style='border-collapse:collapse;border-color:#e2e8f0;'>"
        "<tr bgcolor='#f8fafc'><th>ID</th><th>标题</th><th>目的地</th><th>热度/评分</th></tr>%13</table>"
        "<h4 style='margin:12px 0 6px;'>💬 发布的全部评论（%14）</h4>"
        "<table width='100%' cellspacing='0' cellpadding='6' border='1' style='border-collapse:collapse;border-color:#e2e8f0;'>"
        "<tr bgcolor='#f8fafc'><th>ID</th><th>所属游记</th><th>评论原文</th><th>状态</th></tr>%15</table>"
        "</div>")
                             .arg(detail.profile.name.toHtmlEscaped())
                             .arg(detail.profile.uid)
                             .arg(detail.profile.role == QLatin1String("admin") ? QStringLiteral("管理员")
                                                                                : QStringLiteral("普通用户"))
                             .arg(formatBanDetail(detail.profile.status, detail.profile.banReason,
                                                  detail.profile.banUntil)
                                      .toHtmlEscaped())
                             .arg(formatTimestamp(detail.profile.createdAt))
                             .arg(formatTimestamp(detail.profile.lastLoginAt))
                             .arg(detail.profile.interests.isEmpty()
                                      ? QStringLiteral("未设置")
                                      : detail.profile.interests.join(QStringLiteral("、")).toHtmlEscaped())
                             .arg(detail.profile.favorites.size())
                             .arg(favHtml)
                             .arg(detail.profile.history.size())
                             .arg(histHtml)
                             .arg(detail.diaries.size())
                             .arg(diaryRows)
                             .arg(detail.comments.size())
                             .arg(commRows);

    browser->setHtml(html);
    vbox->addWidget(browser, 1);

    auto* closeBtn = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(closeBtn, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    vbox->addWidget(closeBtn);
    dlg.exec();
}

void AdminConsolePage::openBanDialogForUser(int uid, const QString& name, const QString& currentStatus) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    if (uid == session_->currentUid()) {
        QMessageBox::warning(this, QStringLiteral("操作受限"), QStringLiteral("不能封禁或禁言当前登录的管理员账号。"));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("封禁 / 禁言处置 · %1（UID #%2）").arg(name).arg(uid));
    dlg.resize(440, 240);

    auto* form = new QFormLayout(&dlg);
    form->setContentsMargins(20, 18, 20, 18);
    form->setSpacing(12);

    auto* modeCombo = new QComboBox(&dlg);
    modeCombo->addItem(QStringLiteral("🚫 封禁账号（禁止登录与全部操作）"), QStringLiteral("banned"));
    modeCombo->addItem(QStringLiteral("🔇 禁言账号（允许登录但禁止发评论/发游记）"), QStringLiteral("muted"));
    modeCombo->addItem(QStringLiteral("✅ 解除封禁/禁言（恢复正常）"), QStringLiteral("active"));
    if (currentStatus == QLatin1String("muted")) modeCombo->setCurrentIndex(1);

    auto* durationCombo = new QComboBox(&dlg);
    durationCombo->addItem(QStringLiteral("永久生效"), 0.0);
    durationCombo->addItem(QStringLiteral("1 小时"), 1.0);
    durationCombo->addItem(QStringLiteral("24 小时（1 天）"), 24.0);
    durationCombo->addItem(QStringLiteral("72 小时（3 天）"), 72.0);
    durationCombo->addItem(QStringLiteral("168 小时（7 天）"), 168.0);
    durationCombo->addItem(QStringLiteral("720 小时（30 天）"), 720.0);

    auto* reasonEdit = new QLineEdit(&dlg);
    reasonEdit->setPlaceholderText(QStringLiteral("填写处置原因（如：恶意刷屏广告 / 多次发布违禁内容）"));

    form->addRow(QStringLiteral("处置方式："), modeCombo);
    form->addRow(QStringLiteral("生效时长："), durationCombo);
    form->addRow(QStringLiteral("处置原因："), reasonEdit);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确认执行"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);

    if (dlg.exec() != QDialog::Accepted) return;

    QString err;
    if (!store->adminBanUser(uid,
                             modeCombo->currentData().toString(),
                             reasonEdit->text().trimmed(),
                             durationCombo->currentData().toDouble(),
                             &err)) {
        QMessageBox::warning(this, QStringLiteral("处置失败"), err);
        return;
    }
    refreshDashboard();
    refreshUsers();
    refreshComments();
    refreshLogs();
    emit usersChanged();
    QMessageBox::information(this, QStringLiteral("操作成功"),
                             QStringLiteral("已更新用户「%1」的账号状态，并实时生效。").arg(name));
}

void AdminConsolePage::onBanUser() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一名用户。"));
        return;
    }
    const auto& u = cachedUsers_[row];
    openBanDialogForUser(u.uid, u.name, u.status);
}

void AdminConsolePage::onUnbanUser() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一名用户。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    const auto& u = cachedUsers_[row];
    QString err;
    if (!store->adminBanUser(u.uid, QStringLiteral("active"), QStringLiteral("管理员手动解封"), 0.0, &err)) {
        QMessageBox::warning(this, QStringLiteral("解封失败"), err);
        return;
    }
    refreshDashboard();
    refreshUsers();
    refreshComments();
    refreshLogs();
    emit usersChanged();
    QMessageBox::information(this, QStringLiteral("已解封"),
                             QStringLiteral("用户「%1」已恢复正常状态。").arg(u.name));
}

void AdminConsolePage::onToggleUserRole() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一名用户。"));
        return;
    }
    const auto& u = cachedUsers_[row];
    const bool toAdmin = (u.role != QLatin1String("admin"));
    QString err;
    if (!session_->setRole(u.uid, toAdmin, &err)) {
        QMessageBox::warning(this, QStringLiteral("角色变更失败"), err);
        return;
    }
    refreshDashboard();
    refreshUsers();
    refreshLogs();
}

void AdminConsolePage::onResetUserPassword() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一名用户。"));
        return;
    }
    const auto& u = cachedUsers_[row];
    bool ok = false;
    const QString pwd = QInputDialog::getText(
        this, QStringLiteral("重置用户口令"),
        QStringLiteral("为用户「%1」设置新口令（至少 4 位）：").arg(u.name),
        QLineEdit::Password, QString(), &ok);
    if (!ok || pwd.isEmpty()) return;

    QString err;
    if (!session_->resetPasswordFor(u.uid, pwd, &err)) {
        QMessageBox::warning(this, QStringLiteral("重置失败"), err);
        return;
    }
    refreshLogs();
    QMessageBox::information(this, QStringLiteral("重置成功"),
                             QStringLiteral("已重置用户「%1」的登录密码。").arg(u.name));
}

void AdminConsolePage::onDeleteUser() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一名用户。"));
        return;
    }
    const auto& u = cachedUsers_[row];
    if (QMessageBox::question(
            this, QStringLiteral("确认删除账号"),
            QStringLiteral("确定要永久删除用户「%1」（UID #%2）及其收藏、足迹与令牌吗？此操作不可撤销。")
                .arg(u.name)
                .arg(u.uid)) != QMessageBox::Yes) {
        return;
    }
    QString err;
    if (!session_->removeUser(u.uid, &err)) {
        QMessageBox::warning(this, QStringLiteral("删除失败"), err);
        return;
    }
    refreshDashboard();
    refreshUsers();
    refreshLogs();
}

// ---------------------------------------------------------------------------
// 评论封禁屏蔽 / 恢复 / 删除 / 全站扫描
// ---------------------------------------------------------------------------
void AdminConsolePage::onHideComment() {
    const int row = commentsTable_->currentRow();
    if (row < 0 || row >= cachedComments_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一条评论。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    const auto& c = cachedComments_[row];

    bool ok = false;
    const QString defaultReason =
        c.matchedBannedWords.isEmpty()
            ? QStringLiteral("违反社区评论规范")
            : QStringLiteral("包含违禁词：%1").arg(c.matchedBannedWords.join(QStringLiteral("、")));
    const QString reason = QInputDialog::getText(
        this, QStringLiteral("封禁屏蔽评论 #%1").arg(c.id),
        QStringLiteral("屏蔽原因（前台将显示「该评论因违规已被管理员屏蔽」）："),
        QLineEdit::Normal, defaultReason, &ok);
    if (!ok) return;

    QString err;
    if (!store->adminSetCommentStatus(c.id, QStringLiteral("hidden"), reason.trimmed(), &err)) {
        QMessageBox::warning(this, QStringLiteral("操作失败"), err);
        return;
    }
    refreshDashboard();
    refreshComments();
    refreshLogs();
    emit diariesChanged();
}

void AdminConsolePage::onRestoreComment() {
    const int row = commentsTable_->currentRow();
    if (row < 0 || row >= cachedComments_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一条评论。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    const auto& c = cachedComments_[row];
    QString err;
    if (!store->adminSetCommentStatus(c.id, QStringLiteral("normal"), QString(), &err)) {
        QMessageBox::warning(this, QStringLiteral("恢复失败"), err);
        return;
    }
    refreshDashboard();
    refreshComments();
    refreshLogs();
    emit diariesChanged();
}

void AdminConsolePage::onDeleteComment() {
    const int row = commentsTable_->currentRow();
    if (row < 0 || row >= cachedComments_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一条评论。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    const auto& c = cachedComments_[row];
    if (QMessageBox::question(
            this, QStringLiteral("彻底删除评论"),
            QStringLiteral("确认永久删除评论 #%1（作者：%2）及其楼中楼回复？删除后不可恢复。")
                .arg(c.id)
                .arg(c.author)) != QMessageBox::Yes) {
        return;
    }
    int deletedCount = 0;
    QString err;
    if (!store->adminDeleteComment(c.id, &deletedCount, &err)) {
        QMessageBox::warning(this, QStringLiteral("删除失败"), err);
        return;
    }
    refreshDashboard();
    refreshComments();
    refreshLogs();
    emit diariesChanged();
    QMessageBox::information(this, QStringLiteral("删除完成"),
                             QStringLiteral("已彻底删除评论 #%1（含楼中楼共 %2 条）。")
                                 .arg(c.id)
                                 .arg(deletedCount));
}

void AdminConsolePage::onBanCommentAuthor() {
    const int row = commentsTable_->currentRow();
    if (row < 0 || row >= cachedComments_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一条评论。"));
        return;
    }
    const auto& c = cachedComments_[row];
    if (c.authorUid <= 0) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("该评论来自种子演示数据或游客，未关联注册账号 UID。"));
        return;
    }
    openBanDialogForUser(c.authorUid, c.author, c.authorStatus);
}

void AdminConsolePage::onScanComments(const QString& action) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    if (action == QLatin1String("hide")) {
        if (QMessageBox::question(
                this, QStringLiteral("批量屏蔽违规评论"),
                QStringLiteral("将对照当前违禁词库扫描全部正常评论，并自动屏蔽所有命中评论。是否继续？")) !=
            QMessageBox::Yes) {
            return;
        }
    }
    travel::net::AdminScanResult res;
    QString err;
    if (!store->adminScanComments(action, &res, &err)) {
        QMessageBox::warning(this, QStringLiteral("扫描失败"), err);
        return;
    }
    if (action == QLatin1String("preview")) {
        QMessageBox::information(
            this, QStringLiteral("全站违禁词扫描结果"),
            QStringLiteral("已扫描 %1 条正常评论，命中违禁词 %2 条。\n可在下方列表查看红色「违禁词命中」标记，或点击「一键屏蔽违规评论」。")
                .arg(res.scanned)
                .arg(res.matchedCount));
    } else {
        refreshDashboard();
        refreshComments();
        refreshBannedWords();
        refreshLogs();
        emit diariesChanged();
        QMessageBox::information(
            this, QStringLiteral("批量治理完成"),
            QStringLiteral("扫描 %1 条正常评论，命中 %2 条，已成功封禁屏蔽 %3 条。")
                .arg(res.scanned)
                .arg(res.matchedCount)
                .arg(res.affectedCount));
    }
}

// ---------------------------------------------------------------------------
// 违禁词库管理 & 实时测试
// ---------------------------------------------------------------------------
void AdminConsolePage::onAddBannedWords() {
    const QString raw = wordAddInput_->text().trimmed();
    if (raw.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先输入至少一个违禁词。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;

    const QStringList words =
        raw.split(QRegularExpression(QStringLiteral("[,，;；\\r\\n]+")), Qt::SkipEmptyParts);
    int added = 0;
    QString err;
    if (!store->adminAddBannedWords(words,
                                    wordModeCombo_->currentData().toString(),
                                    wordCategoryCombo_->currentText(),
                                    &added, &err)) {
        QMessageBox::warning(this, QStringLiteral("添加失败"), err);
        return;
    }
    wordAddInput_->clear();
    refreshDashboard();
    refreshBannedWords();
    refreshComments();
    refreshLogs();
    QMessageBox::information(this, QStringLiteral("违禁词库已更新"),
                             QStringLiteral("本次提交 %1 个词条（新增 %2 条），已立即对全站评论生效。")
                                 .arg(words.size())
                                 .arg(added));
}

void AdminConsolePage::onToggleWordMode() {
    const int row = wordsTable_->currentRow();
    if (row < 0 || row >= cachedWords_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一条违禁词记录。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    const auto& w = cachedWords_[row];
    const QString nextMode = (w.mode == QLatin1String("block"))
                                 ? QStringLiteral("mask")
                                 : QStringLiteral("block");
    QString err;
    if (!store->adminUpdateBannedWord(w.id, nextMode, w.category, &err)) {
        QMessageBox::warning(this, QStringLiteral("修改失败"), err);
        return;
    }
    refreshBannedWords();
    refreshLogs();
}

void AdminConsolePage::onDeleteBannedWord() {
    const int row = wordsTable_->currentRow();
    if (row < 0 || row >= cachedWords_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一条违禁词记录。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;
    const auto& w = cachedWords_[row];
    QString err;
    if (!store->adminDeleteBannedWord(w.id, &err)) {
        QMessageBox::warning(this, QStringLiteral("删除失败"), err);
        return;
    }
    refreshDashboard();
    refreshBannedWords();
    refreshComments();
    refreshLogs();
}

void AdminConsolePage::onTestModeration() {
    const QString sample = wordTestInput_->text().trimmed();
    if (sample.isEmpty()) return;
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;

    travel::net::AdminModerateTestResult res;
    QString err;
    if (!store->adminTestBannedWords(sample, &res, &err)) {
        QMessageBox::warning(this, QStringLiteral("测试失败"), err);
        return;
    }
    if (res.blocked) {
        wordTestResult_->setStyleSheet(QStringLiteral(
            "font-size:12.5px; font-weight:700; color:#B91C1C; background:#FEF2F2; "
            "border-radius:6px; padding:6px 10px;"));
        wordTestResult_->setText(
            QStringLiteral("🚫 将被直接拦截禁止发布！命中禁止词：%1")
                .arg(res.blockedWords.join(QStringLiteral("、"))));
    } else if (res.filtered) {
        wordTestResult_->setStyleSheet(QStringLiteral(
            "font-size:12.5px; font-weight:700; color:#B45309; background:#FFFBEB; "
            "border-radius:6px; padding:6px 10px;"));
        wordTestResult_->setText(
            QStringLiteral("✦ 将自动打码放行（命中：%1） → 实际展示：%2")
                .arg(res.maskedWords.join(QStringLiteral("、")), res.filteredText));
    } else {
        wordTestResult_->setStyleSheet(QStringLiteral(
            "font-size:12.5px; font-weight:700; color:#047857; background:#ECFDF5; "
            "border-radius:6px; padding:6px 10px;"));
        wordTestResult_->setText(QStringLiteral("✅ 审核通过：未触发任何违禁词规则。"));
    }
}

void AdminConsolePage::onStartLocalBackend() {
    if (session_ == nullptr) return;
    QString err;
    if (!session_->connectLocalBackend(&err)) {
        QMessageBox::warning(this, QStringLiteral("启动本地后端失败"), err);
        return;
    }
    // 已连接本地后端，但当前身份若尚未通过服务端登录获取 Bearer 令牌，则跳登录页完成管理员校验
    travel::net::RemoteStore* store = nullptr;
    if (ensureAdminRemote(&store)) {
        refreshAll();
    } else {
        QMessageBox::information(
            this, QStringLiteral("本地后端已启动"),
            QStringLiteral("本地后端服务已就绪（http://127.0.0.1:8710）。\n"
                           "请在登录页输入管理员账号（默认 admin / admin123456）完成身份校验即可进入。"));
        emit loginRequested();
    }
}

void AdminConsolePage::onOpenWebAdmin() {
    QString baseUrl;
    if (session_ != nullptr && session_->isRemoteBacked() && session_->remoteStore() != nullptr) {
        baseUrl = session_->remoteStore()->config().baseUrl;
    } else {
        QString err;
        if (!LocalBackend::ensureRunning(&baseUrl, &err)) {
            QMessageBox::warning(this, QStringLiteral("无法启动本地后端"), err);
            return;
        }
        if (session_ != nullptr) {
            session_->connectLocalBackend();
        }
    }
    while (baseUrl.endsWith(QLatin1Char('/'))) baseUrl.chop(1);
    QDesktopServices::openUrl(QUrl(baseUrl + QStringLiteral("/admin")));
}

void AdminConsolePage::pollLiveSync() {
    if (syncProbeInFlight_ || syncNam_ == nullptr || !isVisible()) return;
    travel::net::RemoteStore* store = nullptr;
    if (!ensureAdminRemote(&store)) return;

    syncProbeInFlight_ = true;
    QNetworkRequest req(QUrl(store->config().baseUrl + QStringLiteral("/api/sync/version")));
    req.setTransferTimeout(2000);
    QNetworkReply* reply = syncNam_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        syncProbeInFlight_ = false;
        const auto guard = std::unique_ptr<QNetworkReply, void (*)(QNetworkReply*)>(
            reply, [](QNetworkReply* r) { r->deleteLater(); });
        if (reply->error() != QNetworkReply::NoError) return;
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const qint64 uRev = static_cast<qint64>(obj.value(QStringLiteral("usersRev")).toDouble());
        const qint64 cRev = static_cast<qint64>(obj.value(QStringLiteral("commentsRev")).toDouble());
        const qint64 dRev = static_cast<qint64>(obj.value(QStringLiteral("diariesRev")).toDouble());
        const qint64 wRev = static_cast<qint64>(obj.value(QStringLiteral("bannedWordsRev")).toDouble());
        if (uRev <= 0 && cRev <= 0) return;

        if (lastUsersRev_ == 0 && lastCommentsRev_ == 0) {
            lastUsersRev_ = uRev;
            lastCommentsRev_ = cRev;
            lastDiariesRev_ = dRev;
            lastWordsRev_ = wRev;
            return;
        }
        const bool uChanged = (uRev != lastUsersRev_);
        const bool cChanged = (cRev != lastCommentsRev_ || dRev != lastDiariesRev_);
        const bool wChanged = (wRev != lastWordsRev_);
        lastUsersRev_ = uRev;
        lastCommentsRev_ = cRev;
        lastDiariesRev_ = dRev;
        lastWordsRev_ = wRev;

        if (uChanged || cChanged || wChanged) {
            refreshDashboard();
            if (uChanged) refreshUsers(false);
            if (cChanged) {
                refreshDiaries(false);
                refreshComments(false);
            }
            if (wChanged) refreshBannedWords(false);
            refreshLogs();
        }
    });
}

}  // namespace travel::ui
