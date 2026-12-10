// src/ui/personal_center_page.cpp
#include "personal_center_page.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSize>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "app_icons.h"
#include "app_settings.h"
#include "app_theme.h"
#include "motion.h"
#include "services/user_service.h"
#include "splash_screen.h"
#include "storage/attraction_catalog.h"
#include "theme.h"
#include "user_session.h"

namespace travel::ui {

namespace {

const char* kCardStyle =
    "QFrame#PCard { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }";

QString toQt(const std::string& text) { return QString::fromStdString(text); }

QLabel* makeSectionTitle(const QString& text) {
    auto* label = new QLabel(text);
    label->setStyleSheet(QStringLiteral("font-size:14px; font-weight:800; color:#0f172a;"));
    return label;
}

QLabel* makeHint(const QString& text) {
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("color:#64748b; font-size:12px;"));
    return label;
}

QLabel* makeStatus() {
    auto* label = new QLabel();
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("font-size:12px; color:#475569;"));
    label->hide();
    return label;
}

void setStatus(QLabel* label, const QString& text, bool ok) {
    if (label == nullptr) return;
    label->setText(text);
    label->setStyleSheet(QStringLiteral("font-size:12px; color:%1;")
                             .arg(ok ? QStringLiteral("#047857") : QStringLiteral("#b91c1c")));
    label->show();
}

// 主窗口的最小尺寸（UnifiedAppWindow::setMinimumSize(1180, 740)）。
// 缩放后若连这个都放不下，窗口会被屏幕裁掉一截 —— 但仍然允许选，
// 只提示：1080p + 150% 缩放的机器逻辑空间本来就只有 1280×720，
// 一刀切置灰会把用户当前正在用的那一档也判死，反而没法改回来。
constexpr int kMinWinWidth = 1180;
constexpr int kMinWinHeight = 740;

// 返回空串 = 这一档在当前屏幕放得下；否则返回给用户看的理由
QString scaleFitsReason(double factor) {
    const QScreen* screen = QGuiApplication::primaryScreen();
    if (screen == nullptr) return QString();
    // availableGeometry 是逻辑像素（Qt 已经折过系统 DPI），除以倍率就是缩放后的可用空间
    const QRect avail = screen->availableGeometry();
    const int logicalW = static_cast<int>(avail.width() / factor);
    const int logicalH = static_cast<int>(avail.height() / factor);
    if (logicalW >= kMinWinWidth && logicalH >= kMinWinHeight) return QString();
    return QStringLiteral("当前屏幕可用 %1×%2，选 %3% 后只剩 %4×%5，窗口可能超出屏幕。")
        .arg(avail.width())
        .arg(avail.height())
        .arg(static_cast<int>(factor * 100.0 + 0.5))
        .arg(logicalW)
        .arg(logicalH);
}

// 当前真正生效的倍率：启动时由 AppSettings 注进环境变量，没注就是 100%。
// 用来区分「已保存」与「重启后生效」，避免用户以为下拉框没反应。
double runningUiScale() {
    const QString env = qEnvironmentVariable("QT_SCALE_FACTOR").trimmed();
    if (env.isEmpty()) return 1.0;
    bool ok = false;
    const double value = env.toDouble(&ok);
    return ok && value > 0.0 ? value : 1.0;
}

void applyReadOnlyTable(QTableWidget* table, const QStringList& headers) {    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(34);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
}

}  // namespace

PersonalCenterPage::PersonalCenterPage(UserSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    stack_ = new QStackedWidget(this);
    loggedOutPage_ = buildLoggedOutPage();
    loggedInPage_ = buildLoggedInPage();
    settingsPage_ = buildSettingsPage();
    stack_->addWidget(loggedOutPage_);
    stack_->addWidget(loggedInPage_);
    stack_->addWidget(settingsPage_);
    root->addWidget(stack_);

    if (session_ != nullptr) {
        connect(session_, &UserSession::currentUserChanged, this, [this](int) { refresh(); });
        connect(session_, &UserSession::profileChanged, this, [this](int) { refresh(); });
        connect(session_, &UserSession::usersChanged, this, [this]() { refresh(); });
    }
    refresh();
}

void PersonalCenterPage::setCatalog(const ts::AttractionCatalog* catalog) {
    catalog_ = catalog;
    refreshLists();
}

// ---------------------------------------------------------------------------
// 未登录态
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildLoggedOutPage() {
    auto* page = new QWidget();
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(24, 24, 24, 24);
    outer->addStretch(1);

    auto* card = new QFrame(page);
    card->setObjectName(QStringLiteral("PCard"));
    card->setStyleSheet(QString::fromUtf8(kCardStyle));
    card->setMaximumWidth(520);
    applyCardShadow(card, 18, 4, 22);

    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(30, 30, 30, 30);
    layout->setSpacing(12);

    auto* avatar = new QLabel(card);
    avatar->setPixmap(makeUserAvatarPixmap(QString(), 76, 0));
    avatar->setAlignment(Qt::AlignCenter);
    layout->addWidget(avatar);

    auto* title = new QLabel(QStringLiteral("登录后查看个人中心"), card);
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QStringLiteral("font-size:19px; font-weight:800; color:#0f172a;"));
    layout->addWidget(title);

    auto* desc = makeHint(QStringLiteral(
        "兴趣画像、收藏与浏览足迹会随账号一起同步；\n管理员还能在这里调整角色、重置口令、删除账号。"));
    desc->setAlignment(Qt::AlignCenter);
    desc->setStyleSheet(QStringLiteral("color:#64748b; font-size:12.5px;"));
    layout->addWidget(desc);

    auto* loginBtn = new QPushButton(QStringLiteral("去登录 / 注册"), card);
    loginBtn->setMinimumHeight(40);
    loginBtn->setMaximumWidth(240);
    loginBtn->setCursor(Qt::PointingHandCursor);
    connect(loginBtn, &QPushButton::clicked, this, &PersonalCenterPage::loginRequested);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    btnRow->addWidget(loginBtn);
    btnRow->addStretch(1);
    layout->addLayout(btnRow);

    // 设置是「本机偏好」，不依赖登录：未登录也要能改开屏 / 记住账号，
    // 否则第一次启动的人必须先注册才能关掉动画，顺序不合理。
    auto* settingsLink = new QPushButton(QStringLiteral("本机设置（开屏动画、记住账号）"), card);
    settingsLink->setCursor(Qt::PointingHandCursor);
    settingsLink->setFlat(true);
    settingsLink->setStyleSheet(QStringLiteral(
        "QPushButton { border:none; background:transparent; color:#2563eb; font-size:12px;"
        "font-weight:600; padding:2px 4px; }"
        "QPushButton:hover { color:#1d4ed8; text-decoration:underline; }"));
    connect(settingsLink, &QPushButton::clicked, this, &PersonalCenterPage::showSettingsPage);
    layout->addWidget(settingsLink, 0, Qt::AlignHCenter);

    outer->addWidget(card, 0, Qt::AlignHCenter);
    outer->addStretch(1);
    return page;
}

// ---------------------------------------------------------------------------
// 统计小卡
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::createStatCard(QLabel** valueLabel, const QString& title,
                                            const QString& accent) {
    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("PCard"));
    card->setStyleSheet(QString::fromUtf8(kCardStyle));
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(2);

    auto* value = new QLabel(QStringLiteral("--"), card);
    value->setStyleSheet(QStringLiteral("font-size:22px; font-weight:800; color:%1;").arg(accent));
    auto* caption = new QLabel(title, card);
    caption->setStyleSheet(QStringLiteral("font-size:12px; color:#64748b;"));
    layout->addWidget(value);
    layout->addWidget(caption);
    if (valueLabel != nullptr) *valueLabel = value;
    return card;
}

// ---------------------------------------------------------------------------
// 已登录态
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildLoggedInPage() {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* container = new QWidget();
    container->setObjectName(QStringLiteral("PCContainer"));
    container->setStyleSheet(QStringLiteral("QWidget#PCContainer { background:#f4f7fb; }"));
    auto* root = new QVBoxLayout(container);
    root->setContentsMargins(22, 18, 22, 22);
    root->setSpacing(14);

    // ---- 头部身份卡 ----
    auto* hero = new QFrame(container);
    hero->setObjectName(QStringLiteral("PCHero"));
    hero->setStyleSheet(QStringLiteral(
        "QFrame#PCHero { background: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
        " stop:0 #0f172a, stop:0.5 #1e3a8a, stop:1 #0369a1); border-radius:14px; }"));
    applyCardShadow(hero, 22, 5, 28);

    auto* heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(24, 20, 24, 20);
    heroLayout->setSpacing(18);

    // 头像列：头像可点（换图）+ 「更换头像 / 恢复默认」两个文字按钮 + 一行反馈
    auto* avatarCol = new QVBoxLayout();
    avatarCol->setSpacing(4);
    avatarButton_ = new QPushButton(hero);
    avatarButton_->setFixedSize(78, 78);
    avatarButton_->setCursor(Qt::PointingHandCursor);
    avatarButton_->setToolTip(QStringLiteral("点击更换头像"));
    avatarButton_->setFlat(true);
    avatarButton_->setStyleSheet(QStringLiteral(
        "QPushButton { border:none; background:transparent; padding:0; }"
        "QPushButton:hover { background:rgba(255,255,255,0.10); border-radius:39px; }"));
    connect(avatarButton_, &QPushButton::clicked, this, &PersonalCenterPage::onChangeAvatar);
    avatarCol->addWidget(avatarButton_, 0, Qt::AlignHCenter);

    auto* avatarLinks = new QHBoxLayout();
    avatarLinks->setSpacing(6);
    avatarLinks->setContentsMargins(0, 0, 0, 0);
    auto* changeLink = new QPushButton(QStringLiteral("更换"), hero);
    changeLink->setCursor(Qt::PointingHandCursor);
    changeLink->setFlat(true);
    changeLink->setStyleSheet(QStringLiteral(
        "QPushButton { border:none; background:transparent; color:#cbd5e1; font-size:11px;"
        "padding:1px 4px; } QPushButton:hover { color:#ffffff; text-decoration:underline; }"));
    connect(changeLink, &QPushButton::clicked, this, &PersonalCenterPage::onChangeAvatar);
    avatarResetBtn_ = new QPushButton(QStringLiteral("恢复默认"), hero);
    avatarResetBtn_->setCursor(Qt::PointingHandCursor);
    avatarResetBtn_->setFlat(true);
    avatarResetBtn_->setVisible(false);
    avatarResetBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { border:none; background:transparent; color:#94a3b8; font-size:11px;"
        "padding:1px 4px; } QPushButton:hover { color:#ffffff; text-decoration:underline; }"));
    connect(avatarResetBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onResetAvatar);
    avatarLinks->addStretch(1);
    avatarLinks->addWidget(changeLink);
    avatarLinks->addWidget(avatarResetBtn_);
    avatarLinks->addStretch(1);
    avatarCol->addLayout(avatarLinks);

    avatarStatus_ = new QLabel(hero);
    avatarStatus_->setStyleSheet(QStringLiteral("color:#a7f3d0; font-size:10.5px;"));
    avatarStatus_->setAlignment(Qt::AlignCenter);
    avatarStatus_->setFixedHeight(14);
    avatarCol->addWidget(avatarStatus_);

    heroLayout->addLayout(avatarCol);

    auto* identityCol = new QVBoxLayout();
    identityCol->setSpacing(3);
    auto* nameRow = new QHBoxLayout();
    nameRow->setSpacing(9);
    nameLabel_ = new QLabel(hero);
    nameLabel_->setStyleSheet(QStringLiteral("color:#ffffff; font-size:23px; font-weight:800;"));
    roleBadge_ = new QLabel(hero);
    roleBadge_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    nameRow->addWidget(nameLabel_);
    nameRow->addWidget(roleBadge_);
    nameRow->addStretch(1);
    identityCol->addLayout(nameRow);

    metaLabel_ = new QLabel(hero);
    metaLabel_->setStyleSheet(QStringLiteral("color:#cbd5e1; font-size:12.5px;"));
    identityCol->addWidget(metaLabel_);
    identityCol->addStretch(1);
    heroLayout->addLayout(identityCol, 1);

    // 右上角动作：设置（本机偏好）+ 退出登录
    auto* heroActions = new QVBoxLayout();
    heroActions->setSpacing(8);
    auto* settingsBtn = new QPushButton(QStringLiteral("设置"), hero);
    settingsBtn->setCursor(Qt::PointingHandCursor);
    settingsBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.10); color:#e2e8f0;"
        "border:1px solid rgba(255,255,255,0.28); border-radius:8px;"
        "padding:7px 18px; font-size:12.5px; font-weight:700; }"
        "QPushButton:hover { background:rgba(255,255,255,0.22); color:#ffffff; }"));
    connect(settingsBtn, &QPushButton::clicked, this, &PersonalCenterPage::showSettingsPage);

    auto* logoutBtn = new QPushButton(QStringLiteral("退出登录"), hero);
    logoutBtn->setCursor(Qt::PointingHandCursor);
    logoutBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.15); color:#ffffff;"
        "border:1px solid rgba(255,255,255,0.42); border-radius:8px;"
        "padding:8px 16px; font-size:12.5px; font-weight:700; }"
        "QPushButton:hover { background:rgba(255,255,255,0.26); }"));
    connect(logoutBtn, &QPushButton::clicked, this, [this]() {
        if (session_ != nullptr) session_->logout();
    });
    heroActions->addWidget(settingsBtn, 0, Qt::AlignRight);
    heroActions->addWidget(logoutBtn, 0, Qt::AlignRight);
    heroActions->addStretch(1);
    heroLayout->addLayout(heroActions);
    root->addWidget(hero);

    // ---- 统计条 ----
    auto* statsRow = new QHBoxLayout();
    statsRow->setSpacing(12);
    statsRow->addWidget(createStatCard(&statTags_, QStringLiteral("兴趣标签"),
                                       QStringLiteral("#2563eb")));
    statsRow->addWidget(createStatCard(&statFavs_, QStringLiteral("收藏景点"),
                                       QStringLiteral("#d97706")));
    statsRow->addWidget(createStatCard(&statHist_, QStringLiteral("浏览足迹"),
                                       QStringLiteral("#059669")));
    statsRow->addWidget(createStatCard(&statRole_, QStringLiteral("账号角色"),
                                       QStringLiteral("#7c3aed")));
    root->addLayout(statsRow);

    // ---- 两列主体 ----
    auto* columns = new QHBoxLayout();
    columns->setSpacing(14);

    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(14);

    // 资料 + 兴趣
    auto* profileCard = new QGroupBox(QStringLiteral("个人资料与兴趣画像"), container);
    auto* profileLayout = new QVBoxLayout(profileCard);
    profileLayout->setSpacing(8);
    profileMetaLabel_ = new QLabel(profileCard);
    profileMetaLabel_->setWordWrap(true);
    profileMetaLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:12.5px;"));
    profileLayout->addWidget(profileMetaLabel_);

    auto* tagRow = new QHBoxLayout();
    tagInput_ = new QLineEdit(profileCard);
    tagInput_->setPlaceholderText(QStringLiteral("添加兴趣标签，如「江南古镇」"));
    auto* addTagBtn = new QPushButton(QStringLiteral("添加"), profileCard);
    addTagBtn->setProperty("role", QStringLiteral("secondary"));
    tagRow->addWidget(tagInput_, 1);
    tagRow->addWidget(addTagBtn);
    profileLayout->addLayout(tagRow);

    tagList_ = new QListWidget(profileCard);
    tagList_->setMinimumHeight(104);
    tagList_->setMaximumHeight(132);
    tagList_->setToolTip(QStringLiteral("双击标签可删除"));
    profileLayout->addWidget(tagList_);

    auto* tagFoot = new QHBoxLayout();
    auto* saveTagsBtn = new QPushButton(QStringLiteral("保存画像并同步推荐"), profileCard);
    saveTagsBtn->setMinimumHeight(32);
    profileStatus_ = makeStatus();
    tagFoot->addWidget(saveTagsBtn);
    tagFoot->addWidget(profileStatus_, 1);
    profileLayout->addLayout(tagFoot);
    leftCol->addWidget(profileCard);

    // 安全设置
    auto* pwdCard = new QGroupBox(QStringLiteral("安全设置 · 修改口令"), container);
    auto* pwdLayout = new QVBoxLayout(pwdCard);
    pwdLayout->setSpacing(7);
    oldPwdInput_ = new QLineEdit(pwdCard);
    oldPwdInput_->setEchoMode(QLineEdit::Password);
    oldPwdInput_->setPlaceholderText(QStringLiteral("原口令"));
    newPwdInput_ = new QLineEdit(pwdCard);
    newPwdInput_->setEchoMode(QLineEdit::Password);
    newPwdInput_->setPlaceholderText(QStringLiteral("新口令（至少 6 位）"));
    confirmPwdInput_ = new QLineEdit(pwdCard);
    confirmPwdInput_->setEchoMode(QLineEdit::Password);
    confirmPwdInput_->setPlaceholderText(QStringLiteral("再输入一次新口令"));
    pwdLayout->addWidget(oldPwdInput_);
    pwdLayout->addWidget(newPwdInput_);
    pwdLayout->addWidget(confirmPwdInput_);

    auto* pwdFoot = new QHBoxLayout();
    savePwdBtn_ = new QPushButton(QStringLiteral("更新口令"), pwdCard);
    savePwdBtn_->setMinimumHeight(32);
    pwdStatus_ = makeStatus();
    pwdFoot->addWidget(savePwdBtn_);
    pwdFoot->addWidget(pwdStatus_, 1);
    pwdLayout->addLayout(pwdFoot);
    pwdHint_ = makeHint(QStringLiteral(
        "改密后会按「新口令 + 新盐」重算摘要并立即写盘；旧口令当场失效。"));
    pwdLayout->addWidget(pwdHint_);
    leftCol->addWidget(pwdCard);
    leftCol->addStretch(1);

    columns->addLayout(leftCol, 3);

    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(14);

    auto* favCard = new QGroupBox(QStringLiteral("我的收藏"), container);
    auto* favLayout = new QVBoxLayout(favCard);
    favList_ = new QListWidget(favCard);
    favList_->setMinimumHeight(112);
    favLayout->addWidget(favList_);
    favEmptyHint_ = makeHint(QStringLiteral("还没有收藏。在推荐页选中景点后点「收藏」。"));
    favLayout->addWidget(favEmptyHint_);
    rightCol->addWidget(favCard, 1);

    auto* histCard = new QGroupBox(QStringLiteral("我的浏览足迹"), container);
    auto* histLayout = new QVBoxLayout(histCard);
    histList_ = new QListWidget(histCard);
    histList_->setMinimumHeight(112);
    histLayout->addWidget(histList_);
    histEmptyHint_ = makeHint(QStringLiteral("还没有足迹。打开景点详情会自动记录，最多保留 20 条。"));
    histLayout->addWidget(histEmptyHint_);
    rightCol->addWidget(histCard, 1);

    columns->addLayout(rightCol, 2);
    root->addLayout(columns);

    // ---- 管理员区 ----
    auto* adminBox = new QGroupBox(QStringLiteral("用户管理 · 仅管理员可操作"), container);
    auto* adminLayout = new QVBoxLayout(adminBox);
    adminLayout->setSpacing(8);

    adminGuardLabel_ = new QLabel(adminBox);
    adminGuardLabel_->setWordWrap(true);
    adminGuardLabel_->setStyleSheet(QStringLiteral(
        "background:#fff7ed; color:#9a3412; border:1px solid #fed7aa;"
        "border-radius:7px; padding:7px 10px; font-size:12px;"));
    adminLayout->addWidget(adminGuardLabel_);

    adminTable_ = new QTableWidget(0, 5, adminBox);
    applyReadOnlyTable(adminTable_, {QStringLiteral("uid"), QStringLiteral("用户名"),
                                     QStringLiteral("角色"), QStringLiteral("兴趣 / 收藏"),
                                     QStringLiteral("足迹")});
    adminTable_->setMinimumHeight(196);  // 让 5 个账号一次看全（表头 + 5×34）
    adminLayout->addWidget(adminTable_);

    auto* adminBtns = new QHBoxLayout();
    promoteBtn_ = new QPushButton(QStringLiteral("设为管理员"), adminBox);
    promoteBtn_->setProperty("role", QStringLiteral("accent"));
    demoteBtn_ = new QPushButton(QStringLiteral("降为普通用户"), adminBox);
    demoteBtn_->setProperty("role", QStringLiteral("secondary"));
    resetPwdBtn_ = new QPushButton(QStringLiteral("重置选中账号口令"), adminBox);
    resetPwdBtn_->setProperty("role", QStringLiteral("secondary"));
    deleteBtn_ = new QPushButton(QStringLiteral("删除选中账号"), adminBox);
    deleteBtn_->setProperty("role", QStringLiteral("secondary"));
    adminBtns->addWidget(promoteBtn_);
    adminBtns->addWidget(demoteBtn_);
    adminBtns->addWidget(resetPwdBtn_);
    adminBtns->addWidget(deleteBtn_);
    adminBtns->addStretch(1);
    adminLayout->addLayout(adminBtns);

    adminStatus_ = makeStatus();
    adminLayout->addWidget(adminStatus_);
    adminGroup_ = adminBox;
    // 用户管理 / 封禁 / 审核功能已整体迁移至独立管理员工作台（AdminConsolePage）与 Web 管理后台，
    // 个人中心保持纯粹的用户资料与偏好设置视图，不再向用户端暴露后台管理表。
    adminGroup_->setVisible(false);
    root->addWidget(adminBox);

    root->addStretch(1);
    scroll->setWidget(container);

    // ---- 连接 ----
    connect(addTagBtn, &QPushButton::clicked, this, &PersonalCenterPage::onAddTag);
    connect(tagInput_, &QLineEdit::returnPressed, this, &PersonalCenterPage::onAddTag);
    connect(saveTagsBtn, &QPushButton::clicked, this, &PersonalCenterPage::onSaveTags);
    connect(tagList_, &QListWidget::itemDoubleClicked, this, &PersonalCenterPage::onRemoveTag);
    connect(savePwdBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onSavePassword);
    connect(confirmPwdInput_, &QLineEdit::returnPressed, this,
            &PersonalCenterPage::onSavePassword);
    connect(promoteBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onPromote);
    connect(demoteBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onDemote);
    connect(resetPwdBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onResetPassword);
    connect(deleteBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onDeleteUser);

    auto openSpot = [this](QListWidgetItem* item) {
        if (item == nullptr) return;
        emit openSpotRequested(item->text());
    };
    connect(favList_, &QListWidget::itemDoubleClicked, this, openSpot);
    connect(histList_, &QListWidget::itemDoubleClicked, this, openSpot);

    return scroll;
}

// ---------------------------------------------------------------------------
// 设置页（本机偏好）
// ---------------------------------------------------------------------------
// 放在个人中心里的第三页，而不是弹窗：设置项会越来越多（启动、动效、数据），
// 弹窗迟早要加滚动条，不如一开始就是可滚动的整页。
// 未登录也能进：开屏动画与「记住账号」都发生在登录之前。
QWidget* PersonalCenterPage::buildSettingsPage() {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* container = new QWidget();
    container->setObjectName(QStringLiteral("PCSettingsContainer"));
    container->setStyleSheet(QStringLiteral("QWidget#PCSettingsContainer { background:#f4f7fb; }"));
    auto* root = new QVBoxLayout(container);
    root->setContentsMargins(22, 18, 22, 22);
    root->setSpacing(14);

    // ---- 页头：返回 + 标题 ----
    auto* head = new QHBoxLayout();
    head->setSpacing(14);
    auto* backBtn = new QPushButton(QStringLiteral("← 返回"), container);
    backBtn->setProperty("role", QStringLiteral("secondary"));
    backBtn->setCursor(Qt::PointingHandCursor);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        if (stack_ == nullptr) return;
        const bool loggedIn = session_ != nullptr && session_->isLoggedIn();
        motion::switchStack(stack_, loggedIn ? loggedInPage_ : loggedOutPage_,
                            motion::Axis::Horizontal);
    });
    head->addWidget(backBtn, 0, Qt::AlignVCenter);

    auto* headText = new QVBoxLayout();
    headText->setSpacing(1);
    auto* title = new QLabel(QStringLiteral("设置"), container);
    title->setStyleSheet(QStringLiteral("font-size:20px; font-weight:800; color:#0f172a;"));
    headText->addWidget(title);
    headText->addWidget(makeHint(QStringLiteral("本机偏好：跟着这台设备走，换账号登录不会被改掉。")));
    head->addLayout(headText, 1);

    // 当前数据源徽标：这次的账号/收藏/日记到底读的是服务器还是本地 CSV。
    // 服务器配错了（或断网兜底）时，这一枚徽标是最直接的线索。
    modeBadge_ = new QLabel(container);
    modeBadge_->setAlignment(Qt::AlignCenter);
    head->addWidget(modeBadge_, 0, Qt::AlignTop);

    root->addLayout(head);

    // ---- 启动体验 ----
    auto* startupCard = new QGroupBox(QStringLiteral("启动体验"), container);
    auto* startupLayout = new QVBoxLayout(startupCard);
    startupLayout->setSpacing(9);

    auto* splashRow = new QHBoxLayout();
    splashRow->setSpacing(10);
    auto* splashLabel = new QLabel(QStringLiteral("开屏动画"), startupCard);
    splashLabel->setStyleSheet(QStringLiteral("font-size:12.5px; font-weight:700; color:#334155;"));
    splashModeBox_ = new QComboBox(startupCard);
    splashModeBox_->setCursor(Qt::PointingHandCursor);
    splashModeBox_->setMinimumWidth(210);
    for (const auto mode : {AppSettings::SplashMode::kFirstRun, AppSettings::SplashMode::kAlways,
                            AppSettings::SplashMode::kNever}) {
        // data 存枚举值：下拉框顺序变了也不会写错策略
        splashModeBox_->addItem(AppSettings::splashModeName(mode), static_cast<int>(mode));
    }
    splashRow->addWidget(splashLabel);
    splashRow->addWidget(splashModeBox_);
    splashRow->addStretch(1);
    startupLayout->addLayout(splashRow);

    splashHint_ = makeHint(QString());
    startupLayout->addWidget(splashHint_);

    auto* splashBtns = new QHBoxLayout();
    splashBtns->setSpacing(8);
    previewSplashBtn_ = new QPushButton(QStringLiteral("预览一次"), startupCard);
    previewSplashBtn_->setProperty("role", QStringLiteral("secondary"));
    previewSplashBtn_->setCursor(Qt::PointingHandCursor);
    splashBtns->addWidget(previewSplashBtn_);
    auto* resetFirstBtn = new QPushButton(QStringLiteral("重置为首次启动"), startupCard);
    resetFirstBtn->setProperty("role", QStringLiteral("secondary"));
    resetFirstBtn->setCursor(Qt::PointingHandCursor);
    splashBtns->addWidget(resetFirstBtn);
    splashBtns->addStretch(1);
    startupLayout->addLayout(splashBtns);

    splashStatus_ = makeStatus();
    startupLayout->addWidget(splashStatus_);
    root->addWidget(startupCard);

    // ---- 界面（缩放 + 快捷键） ----
    // 快捷键不做独立卡片：并进这一张，「界面」刚好能一屏看到，也少一层边框。
    auto* uiCard = new QGroupBox(QStringLiteral("界面与操作"), container);
    auto* uiLayout = new QVBoxLayout(uiCard);
    uiLayout->setSpacing(9);

    // ---- 主题：浅色 / 深色 / 跟随系统 ----
    // 放在缩放前面，因为它是这组里唯一「改完立刻能看到效果」的设置。
    auto* themeRow = new QHBoxLayout();
    themeRow->setSpacing(10);
    auto* themeLabel = new QLabel(QStringLiteral("界面主题"), uiCard);
    themeLabel->setStyleSheet(QStringLiteral("font-size:12.5px; font-weight:700; color:#334155;"));
    themeModeBox_ = new QComboBox(uiCard);
    themeModeBox_->setCursor(Qt::PointingHandCursor);
    themeModeBox_->setMinimumWidth(240);
    for (const auto mode : {AppSettings::ThemeMode::kLight, AppSettings::ThemeMode::kDark,
                             AppSettings::ThemeMode::kSystem}) {
        themeModeBox_->addItem(AppSettings::themeModeName(mode), static_cast<int>(mode));
    }
    themeRow->addWidget(themeLabel);
    themeRow->addWidget(themeModeBox_);
    themeRow->addStretch(1);
    uiLayout->addLayout(themeRow);

    themeHint_ = makeHint(QString());
    uiLayout->addWidget(themeHint_);

    // 界面动效：即时生效，关闭后所有过渡退化为直接到最终状态
    motionCheck_ = new motion::ToggleSwitch(
        QStringLiteral("启用界面过渡动效（页面切换、弹窗、按钮反馈、面板展开）"), uiCard);
    uiLayout->addWidget(motionCheck_);
    uiLayout->addWidget(makeHint(
        QStringLiteral("动效时长 200–320ms，只用于操作反馈；低配电脑或投影演示时可关闭。")));
    connect(motionCheck_, &QCheckBox::toggled, this, [](bool on) {
        AppSettings::setMotionEnabled(on);
        motion::setEnabled(on);
    });

    auto* scaleRow = new QHBoxLayout();
    scaleRow->setSpacing(10);
    auto* scaleLabel = new QLabel(QStringLiteral("界面缩放"), uiCard);
    scaleLabel->setStyleSheet(QStringLiteral("font-size:12.5px; font-weight:700; color:#334155;"));
    uiScaleBox_ = new QComboBox(uiCard);
    uiScaleBox_->setCursor(Qt::PointingHandCursor);
    uiScaleBox_->setMinimumWidth(240);
    for (const auto scale : {AppSettings::UiScale::kCompact, AppSettings::UiScale::kNormal,
                             AppSettings::UiScale::kComfort}) {
        // data 存枚举值：顺序调整也不会写错档位
        uiScaleBox_->addItem(AppSettings::uiScaleName(scale), static_cast<int>(scale));
        // 放不下的档位只加提示、不置灰：见 scaleFitsReason 上的注释
        uiScaleBox_->setItemData(uiScaleBox_->count() - 1,
                                 scaleFitsReason(AppSettings::uiScaleFactor(scale)),
                                 Qt::ToolTipRole);
    }
    scaleRow->addWidget(scaleLabel);
    scaleRow->addWidget(uiScaleBox_);
    scaleRow->addStretch(1);
    uiLayout->addLayout(scaleRow);

    uiScaleHint_ = makeHint(QString());
    uiLayout->addWidget(uiScaleHint_);

    auto* scaleBtns = new QHBoxLayout();
    scaleBtns->setSpacing(8);
    auto* restartBtn = new QPushButton(QStringLiteral("立即重启应用"), uiCard);
    restartBtn->setProperty("role", QStringLiteral("secondary"));
    restartBtn->setCursor(Qt::PointingHandCursor);
    connect(restartBtn, &QPushButton::clicked, this, &PersonalCenterPage::onRestartApp);
    uiScaleStatus_ = makeStatus();
    scaleBtns->addWidget(restartBtn, 0);
    scaleBtns->addStretch(1);
    scaleBtns->addWidget(uiScaleStatus_, 1);
    uiLayout->addLayout(scaleBtns);

    // 细分隔线：缩放是「可改的设置」，快捷键是「只读速查」，视觉上分一下
    auto* divider = new QFrame(uiCard);
    divider->setFrameShape(QFrame::HLine);
    divider->setStyleSheet(QStringLiteral("color:#e2e8f0;"));
    uiLayout->addWidget(divider);

    // 这里的每一条都对应代码里真实存在的按键：不写「计划中」的快捷键，
    // 否则用户按了没反应，比没有这张表更糟。
    auto* keyGrid = new QGridLayout();
    keyGrid->setHorizontalSpacing(16);
    keyGrid->setVerticalSpacing(7);
    struct KeyHint {
        const char* keys;
        const char* what;
    };
    const KeyHint kHints[] = {
        {"Ctrl + 1 … 6", "切换主页面（首页 / 推荐 / 导航 / 日记 / AI / 个人中心）"},
        {"Ctrl + P", "打开设置（Ctrl + , 亦可；被输入法占用时用这个）"},
        {"Enter", "登录、注册、AI 输入框里直接提交"},
        {"Esc", "跳过开屏动画；关闭当前弹窗"},
        {"单击开屏", "立即跳过开屏动画"},
    };
    // 两列排：5 条压成 3 行，尽量让整张卡片留在首屏
    int keyIndex = 0;
    for (const auto& hint : kHints) {
        const int row = keyIndex / 2;
        const int col = (keyIndex % 2) * 2;
        auto* keyLabel = new QLabel(QString::fromUtf8(hint.keys), uiCard);
        keyLabel->setStyleSheet(QStringLiteral(
            "background:#f1f5f9; border:1px solid #e2e8f0; border-radius:6px;"
            "padding:3px 9px; color:#334155; font-size:11.5px; font-weight:700;"));
        keyLabel->setAlignment(Qt::AlignCenter);
        keyGrid->addWidget(keyLabel, row, col);
        auto* what = makeHint(QString::fromUtf8(hint.what));
        what->setWordWrap(false);
        keyGrid->addWidget(what, row, col + 1);
        ++keyIndex;
    }
    keyGrid->setColumnStretch(1, 1);
    keyGrid->setColumnStretch(3, 1);
    uiLayout->addLayout(keyGrid);
    root->addWidget(uiCard);

    // ---- 登录与本机 ----
    auto* loginCard = new QGroupBox(QStringLiteral("登录与本机"), container);
    auto* loginLayout = new QVBoxLayout(loginCard);
    loginLayout->setSpacing(9);
    rememberCheck_ = new motion::ToggleSwitch(
        QStringLiteral("在这台设备上记住登录状态（下次启动自动登录）"), loginCard);
    rememberCheck_->setCursor(Qt::PointingHandCursor);
    loginLayout->addWidget(rememberCheck_);

    rememberHint_ = makeHint(QString());
    loginLayout->addWidget(rememberHint_);

    auto* rememberRow = new QHBoxLayout();
    rememberRow->setSpacing(10);
    clearRememberBtn_ = new QPushButton(QStringLiteral("清除本机登录令牌"), loginCard);
    clearRememberBtn_->setProperty("role", QStringLiteral("secondary"));
    clearRememberBtn_->setCursor(Qt::PointingHandCursor);
    rememberStatus_ = makeStatus();
    rememberRow->addWidget(clearRememberBtn_, 0);
    // 显式占位：状态标签隐藏时若只靠它的 stretch，按钮会被摊满整行
    rememberRow->addStretch(1);
    rememberRow->addWidget(rememberStatus_, 1);
    loginLayout->addLayout(rememberRow);
    root->addWidget(loginCard);

    // ---- 账户数据位置（只读，排障用） ----
    auto* dataCard = new QGroupBox(QStringLiteral("账户数据位置"), container);
    auto* dataLayout = new QVBoxLayout(dataCard);
    dataLayout->setSpacing(9);

    dataSourceLabel_ = new QLabel(dataCard);
    dataSourceLabel_->setWordWrap(true);
    dataSourceLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    dataSourceLabel_->setStyleSheet(QStringLiteral("color:#334155; font-size:12.5px; font-weight:600;"));
    dataLayout->addWidget(dataSourceLabel_);

    dataPathLabel_ = new QLabel(dataCard);
    dataPathLabel_->setWordWrap(true);
    dataPathLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    dataPathLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:12px;"));
    dataLayout->addWidget(dataPathLabel_);

    auto* dataRow = new QHBoxLayout();
    auto* openDirBtn = new QPushButton(QStringLiteral("打开数据目录"), dataCard);
    openDirBtn->setProperty("role", QStringLiteral("secondary"));
    openDirBtn->setCursor(Qt::PointingHandCursor);
    connect(openDirBtn, &QPushButton::clicked, this, &PersonalCenterPage::onOpenDataDir);
    dataRow->addWidget(openDirBtn);
    dataRow->addStretch(1);
    dataLayout->addLayout(dataRow);
    dataLayout->addWidget(makeHint(
        QStringLiteral("账号表与头像都放在仓库的 data/users/ 下；服务器模式下账号表以服务端为准，"
                       "本地文件只是离线快照。")));
    root->addWidget(dataCard);

    // ---- 页脚：恢复默认 ----
    auto* foot = new QHBoxLayout();
    foot->setSpacing(10);
    auto* resetAllBtn = new QPushButton(QStringLiteral("恢复默认设置"), container);
    resetAllBtn->setProperty("role", QStringLiteral("secondary"));
    resetAllBtn->setCursor(Qt::PointingHandCursor);
    connect(resetAllBtn, &QPushButton::clicked, this, &PersonalCenterPage::onResetSettings);
    settingsStatus_ = makeStatus();
    foot->addWidget(resetAllBtn, 0);
    foot->addStretch(1);
    foot->addWidget(settingsStatus_, 1);
    root->addLayout(foot);

    root->addWidget(makeHint(
        QStringLiteral("这些偏好只保存在本机（QSettings），换设备不会同步；"
                       "账号资料、兴趣画像、收藏与足迹仍以服务器为准。")));

    root->addStretch(1);
    scroll->setWidget(container);

    connect(splashModeBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &PersonalCenterPage::onSplashModeChanged);
    connect(uiScaleBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &PersonalCenterPage::onUiScaleChanged);
    connect(themeModeBox_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &PersonalCenterPage::onThemeModeChanged);
    connect(previewSplashBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onPreviewSplash);
    connect(resetFirstBtn, &QPushButton::clicked, this,
            &PersonalCenterPage::onResetSplashFirstRun);
    connect(rememberCheck_, &QCheckBox::toggled, this, &PersonalCenterPage::onToggleRemember);
    connect(clearRememberBtn_, &QPushButton::clicked, this,
            &PersonalCenterPage::onClearRemembered);
    return scroll;
}

// ---------------------------------------------------------------------------
// 刷新
// ---------------------------------------------------------------------------
void PersonalCenterPage::refresh() {
    if (stack_ == nullptr || session_ == nullptr) return;
    const bool loggedIn = session_->isLoggedIn();
    // 设置页未登录也能停留：刷新时不要把它顶回登录引导页
    const bool onSettings = stack_->currentWidget() == settingsPage_;
    if (!onSettings) stack_->setCurrentWidget(loggedIn ? loggedInPage_ : loggedOutPage_);
    refreshSettings();
    if (!loggedIn) return;

    refreshHeader();
    refreshLists();
    refreshAdminTable();
    refreshAdminAvailability();
}

void PersonalCenterPage::showSettingsPage() {
    if (stack_ == nullptr || settingsPage_ == nullptr) return;
    motion::switchStack(stack_, settingsPage_, motion::Axis::Horizontal);
    refreshSettings();
}

void PersonalCenterPage::refreshSettings() {
    if (splashModeBox_ != nullptr) {
        // 程序化回填会触发 currentIndexChanged，先挡住信号，避免把读到的值又写一遍
        const QSignalBlocker blocker(splashModeBox_);
        const int index = splashModeBox_->findData(static_cast<int>(AppSettings::splashMode()));
        if (index >= 0) splashModeBox_->setCurrentIndex(index);
    }

    // ---- 主题 ----
    // 读「当前生效的模式」而不是本机偏好：命令行 --theme 只覆盖本次运行、不写偏好，
    // 若读偏好，下拉框会显示浅色而界面其实是深色。
    const auto currentTheme = ThemeManager::instance().mode();
    if (themeModeBox_ != nullptr) {
        // 程序化回填会触发 currentIndexChanged，先挡住信号，避免把读到的值又写一遍
        const QSignalBlocker blocker(themeModeBox_);
        const int index = themeModeBox_->findData(static_cast<int>(currentTheme));
        if (index >= 0) themeModeBox_->setCurrentIndex(index);
    }
    if (themeHint_ != nullptr) {
        const auto mode = currentTheme;
        const bool dark = ThemeManager::instance().isDark();
        QString text;
        if (mode == AppSettings::ThemeMode::kSystem) {
            text = QStringLiteral("跟随系统：当前系统是%1，界面已按%2显示；"
                                  "系统主题变了这里会自动跟着变。")
                       .arg(dark ? QStringLiteral("深色") : QStringLiteral("浅色"),
                            dark ? QStringLiteral("深色") : QStringLiteral("浅色"));
        } else {
            text = QStringLiteral("当前为%1主题 · 切换后立即生效，不需要重启。")
                       .arg(AppSettings::themeModeName(mode));
        }
        themeHint_->setText(text);
    }

    // ---- 界面缩放 ----
    if (motionCheck_ != nullptr) {
        const QSignalBlocker blocker(motionCheck_);
        motionCheck_->setChecked(motion::enabled());
    }
    if (uiScaleBox_ != nullptr) {
        const QSignalBlocker blocker(uiScaleBox_);
        const int index = uiScaleBox_->findData(static_cast<int>(AppSettings::uiScale()));
        if (index >= 0) uiScaleBox_->setCurrentIndex(index);
    }
    if (uiScaleHint_ != nullptr) {
        const double wanted = AppSettings::uiScaleFactor();
        const double running = runningUiScale();
        const bool pending = !qFuzzyCompare(wanted, running);
        const QString reason = scaleFitsReason(wanted);
        QString text = QStringLiteral("整窗等比缩放（字号、间距、图标一起变），重启后生效。");
        if (pending) {
            text = QStringLiteral("已保存为 %1%，当前仍按 %2% 显示：点「立即重启应用」后生效。")
                       .arg(static_cast<int>(wanted * 100.0 + 0.5))
                       .arg(static_cast<int>(running * 100.0 + 0.5));
        }
        if (!reason.isEmpty()) {
            text += QStringLiteral(" ") + reason;
        }
        uiScaleHint_->setText(text);
        uiScaleHint_->setStyleSheet(pending || !reason.isEmpty()
                                        ? QStringLiteral("color:#b45309; font-size:12px;")
                                        : QStringLiteral("color:#64748b; font-size:12px;"));
    }

    // ---- 数据源：这次到底在用服务器还是本地 CSV ----
    const bool remote = session_ != nullptr && session_->isRemoteBacked();
    if (modeBadge_ != nullptr) {
        modeBadge_->setText(remote ? QStringLiteral("● 服务器数据") : QStringLiteral("● 本机数据"));
        modeBadge_->setStyleSheet(
            remote ? QStringLiteral("background:#ecfdf5; color:#047857; border:1px solid #a7f3d0;"
                                    "border-radius:11px; padding:4px 12px; font-size:11.5px;"
                                    "font-weight:700;")
                   : QStringLiteral("background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe;"
                                    "border-radius:11px; padding:4px 12px; font-size:11.5px;"
                                    "font-weight:700;"));
    }
    if (dataSourceLabel_ != nullptr) {
        dataSourceLabel_->setText(
            remote ? QStringLiteral("数据源：服务器（账号、画像、收藏、足迹、日记以服务端为准）")
                   : QStringLiteral("数据源：本机 CSV（离线可用）。若已配置服务器却显示本机，"
                                    "说明本次启动没连上，检查 config/server.json 与网络。"));
    }

    const QString lastPlayed = AppSettings::lastSplashText();
    if (splashHint_ != nullptr) {
        QString text;
        switch (AppSettings::splashMode()) {
            case AppSettings::SplashMode::kAlways:
                text = QStringLiteral("每次启动都播放（约 2.8 秒，单击或按 Esc 可跳过）。");
                if (!lastPlayed.isEmpty()) text += QStringLiteral("上次播放：%1。").arg(lastPlayed);
                break;
            case AppSettings::SplashMode::kNever:
                text = QStringLiteral("启动时不播放，直接进入登录页。想看看效果可以点「预览一次」。");
                break;
            case AppSettings::SplashMode::kFirstRun:
            default:
                text = lastPlayed.isEmpty()
                           ? QStringLiteral("本机还没播放过：下次启动会完整播放一次，之后直接进界面。")
                           : QStringLiteral("已于 %1 播放过，之后启动不再展示。想再看一次，"
                                            "点「重置为首次启动」。")
                                 .arg(lastPlayed);
                break;
        }
        splashHint_->setText(text);
    }

    // ---- 记住账号 ----
    const bool loggedIn = session_ != nullptr && session_->isLoggedIn();
    const int rememberedUid = session_ != nullptr ? session_->rememberedUid() : -1;
    const bool hasToken = rememberedUid > 0;
    const bool currentRemembered = loggedIn && rememberedUid == session_->currentUid();
    const bool otherRemembered = loggedIn && hasToken && !currentRemembered;
    const bool opted = session_ != nullptr ? session_->rememberAccountOptIn() : true;
    if (rememberCheck_ != nullptr) {
        // 已登录时以「本机实际记的是不是当前账号」为准；未登录时显示登录页的默认勾选偏好
        const QSignalBlocker blocker(rememberCheck_);
        rememberCheck_->setChecked(loggedIn ? currentRemembered : opted);
    }
    if (rememberHint_ != nullptr) {
        const ts::UserRecord* me = session_ != nullptr ? session_->currentUser() : nullptr;
        const QString meName = me != nullptr ? toQt(me->name) : QString();
        const QString rememberedName = session_ != nullptr ? session_->rememberedUserName()
                                                           : QString();
        QString text;
        if (currentRemembered) {
            text = QStringLiteral("已记住「%1」：下次启动自动登录。本机只存一枚免登录令牌，"
                                  "不含明文口令，改口令或退出登录后立即失效。")
                       .arg(rememberedName.isEmpty() ? meName : rememberedName);
        } else if (otherRemembered) {
            text = QStringLiteral("本机当前记住的是「%1」，不是当前账号。勾选后改为记住「%2」；"
                                  "取消勾选只清除旧令牌。")
                       .arg(rememberedName.isEmpty() ? QStringLiteral("其它账号") : rememberedName,
                            meName);
        } else if (loggedIn) {
            text = QStringLiteral("当前账号还没写入免登录令牌：勾选后立即写入；"
                                  "服务器模式下需要服务端签发令牌。");
        } else if (hasToken) {
            text = QStringLiteral("本机已记住「%1」：下次启动自动登录。取消勾选可清除。")
                       .arg(rememberedName.isEmpty() ? QStringLiteral("上次登录的账号")
                                                     : rememberedName);
        } else {
            text = QStringLiteral("当前未登录。勾选后下次登录页会默认勾上「记住账号」，"
                                  "登录成功即写入本机令牌。");
        }
        rememberHint_->setText(text);
    }
    if (clearRememberBtn_ != nullptr) clearRememberBtn_->setVisible(hasToken);

    // ---- 数据位置 ----
    if (dataPathLabel_ != nullptr) {
        const QString usersPath = session_ != nullptr ? session_->usersPath() : QString();
        if (usersPath.isEmpty()) {
            dataPathLabel_->setText(
                QStringLiteral("账号表：未找到 data/users/users.csv（当前可能只连服务器）。"));
        } else {
            const QString usersAbs = QFileInfo(usersPath).absoluteFilePath();
            const QString avatarDir = QFileInfo(usersPath).absolutePath() + QStringLiteral("/avatars");
            dataPathLabel_->setText(
                QStringLiteral("账号表：%1\n头像目录：%2")
                    .arg(QDir::toNativeSeparators(usersAbs), QDir::toNativeSeparators(avatarDir)));
        }
    }
}

void PersonalCenterPage::refreshHeader() {
    const ts::UserRecord* me = session_->currentUser();
    if (me == nullptr) return;

    const QString name = toQt(me->name);
    const QString avatarPath = session_->avatarPathFor(me->uid);
    avatarButton_->setIcon(QIcon(makeAvatarPixmap(avatarPath, name, 78, me->uid)));
    avatarButton_->setIconSize(QSize(78, 78));
    if (avatarResetBtn_ != nullptr) avatarResetBtn_->setVisible(!avatarPath.isEmpty());
    nameLabel_->setText(name);

    const bool admin = me->role == ts::UserRole::kAdmin;
    roleBadge_->setText(QString::fromUtf8(ts::userRoleName(me->role)));
    roleBadge_->setStyleSheet(
        admin ? QStringLiteral("background:rgba(139,92,246,0.30); color:#f5f3ff;"
                               "border:1px solid rgba(216,180,254,0.55); border-radius:9px;"
                               "padding:3px 11px; font-size:12px; font-weight:700;")
              : QStringLiteral("background:rgba(255,255,255,0.16); color:#e2e8f0;"
                               "border:1px solid rgba(255,255,255,0.30); border-radius:9px;"
                               "padding:3px 11px; font-size:12px; font-weight:700;"));

    metaLabel_->setText(QStringLiteral("uid=%1 · 兴趣 %2 个 · 收藏 %3 个 · 足迹 %4 条%5")
                            .arg(me->uid)
                            .arg(me->interestTags.size())
                            .arg(me->favorites.size())
                            .arg(me->history.size())
                            .arg(admin ? QStringLiteral(" · 管理员身份") : QString()));

    if (statTags_ != nullptr) statTags_->setText(QString::number(me->interestTags.size()));
    if (statFavs_ != nullptr) statFavs_->setText(QString::number(me->favorites.size()));
    if (statHist_ != nullptr) statHist_->setText(QString::number(me->history.size()));
    if (statRole_ != nullptr) {
        statRole_->setText(admin ? QStringLiteral("管理员") : QStringLiteral("普通"));
        statRole_->setStyleSheet(QStringLiteral("font-size:%1px; font-weight:800; color:#7c3aed;")
                                     .arg(admin ? 20 : 22));
    }

    if (profileMetaLabel_ != nullptr) {
        QString tags;
        for (int i = 0; i < me->interestTags.size(); ++i) {
            if (i > 0) tags += QStringLiteral("、");
            tags += toQt(me->interestTags[i]);
        }
        profileMetaLabel_->setText(
            QStringLiteral("账号 %1 · uid=%2 · %3\n当前画像：%4")
                .arg(name)
                .arg(me->uid)
                .arg(QString::fromUtf8(ts::userRoleName(me->role)))
                .arg(tags.isEmpty() ? QStringLiteral("（尚未设置）") : tags));
    }

    // 兴趣标签列表
    if (tagList_ != nullptr) {
        tagList_->clear();
        for (int i = 0; i < me->interestTags.size(); ++i) {
            tagList_->addItem(toQt(me->interestTags[i]));
        }
    }
}

void PersonalCenterPage::refreshLists() {
    if (favList_ == nullptr || session_ == nullptr) return;
    const ts::UserRecord* me = session_->currentUser();
    if (me == nullptr) return;

    auto fill = [this](QListWidget* list, const ts::ArrayList<int>& uids, QLabel* emptyHint,
                       const QString& suffix) {
        list->clear();
        for (int i = 0; i < uids.size(); ++i) {
            QString name = QStringLiteral("uid=%1").arg(uids[i]);
            if (catalog_ != nullptr) {
                const ts::PoiCandidate* poi = catalog_->byUid(uids[i]);
                if (poi != nullptr) name = toQt(poi->name);
            }
            list->addItem(name + suffix);
        }
        const bool empty = uids.size() == 0;
        list->setVisible(!empty);
        if (emptyHint != nullptr) emptyHint->setVisible(empty);
    };

    fill(favList_, me->favorites, favEmptyHint_, QString());
    fill(histList_, me->history, histEmptyHint_, QString());
}

void PersonalCenterPage::refreshAdminTable() {
    if (adminTable_ == nullptr || session_ == nullptr) return;
    const ts::UserService* service = session_->service();
    if (service == nullptr) return;

    // 记住当前选中行，刷新后尽量还原（否则每次操作都要重新找目标）
    int keepUid = selectedAdminUid();
    adminTable_->setRowCount(0);
    for (int i = 0; i < service->userCount(); ++i) {
        const ts::UserRecord& user = service->users()[i];
        const int row = adminTable_->rowCount();
        adminTable_->insertRow(row);
        auto put = [this, row](int col, const QString& text) {
            adminTable_->setItem(row, col, new QTableWidgetItem(text));
        };
        put(0, QString::number(user.uid));
        put(1, toQt(user.name) + (user.uid == session_->currentUid() ? QStringLiteral("（我）")
                                                                     : QString()));
        put(2, QString::fromUtf8(ts::userRoleName(user.role)));
        put(3, QStringLiteral("%1 / %2").arg(user.interestTags.size()).arg(user.favorites.size()));
        put(4, QString::number(user.history.size()));
        if (user.uid == keepUid) adminTable_->selectRow(row);
    }
}

void PersonalCenterPage::refreshAdminAvailability() {
    const bool remote = session_ != nullptr && session_->isRemoteBacked();
    const bool admin = session_ != nullptr && session_->isAdmin();

    if (pwdHint_ != nullptr) {
        pwdHint_->setText(remote
            ? QStringLiteral("当前账号由服务器托管：改密会实时同步到服务器（PBKDF2 摘要），旧口令当场失效。")
            : QStringLiteral("改密后会按「新口令 + 新盐」重算摘要并立即写盘；旧口令当场失效。"));
        pwdHint_->setStyleSheet(QStringLiteral("color:#64748b; font-size:12px;"));
    }
    for (QLineEdit* input : {oldPwdInput_, newPwdInput_, confirmPwdInput_}) {
        if (input != nullptr) input->setEnabled(true);
    }
    if (savePwdBtn_ != nullptr) savePwdBtn_->setEnabled(true);

    if (adminGroup_ != nullptr) {
        adminGroup_->setVisible(false);
    }
    if (adminGuardLabel_ != nullptr) {
        adminGuardLabel_->setVisible(false);
    }
    for (QPushButton* button : {promoteBtn_, demoteBtn_, resetPwdBtn_, deleteBtn_}) {
        if (button != nullptr) button->setEnabled(admin);
    }
    if (!admin && adminStatus_ != nullptr) adminStatus_->hide();
}

int PersonalCenterPage::selectedAdminUid() const {
    if (adminTable_ == nullptr) return -1;
    const int row = adminTable_->currentRow();
    if (row < 0) return -1;
    QTableWidgetItem* item = adminTable_->item(row, 0);
    return item != nullptr ? item->text().toInt() : -1;
}

// ---------------------------------------------------------------------------
// 画像
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// 头像：选图 → session 裁切落盘 → profileChanged → 本页与账号卡一起刷新
// ---------------------------------------------------------------------------
void PersonalCenterPage::onChangeAvatar() {
    if (session_ == nullptr || !session_->isLoggedIn()) return;
    const QString file = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择头像图片"), QString(),
        QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp *.webp);;所有文件 (*)"));
    if (file.isEmpty()) return;

    QImage image(file);
    if (image.isNull()) {
        if (avatarStatus_ != nullptr) avatarStatus_->setText(QStringLiteral("这张图读不出来"));
        return;
    }
    QString error;
    if (!session_->setAvatar(image, &error)) {
        if (avatarStatus_ != nullptr) avatarStatus_->setText(error);
        return;
    }
    if (avatarStatus_ != nullptr) {
        avatarStatus_->setText(QStringLiteral("头像已更新"));
        // 3 秒后自己消失，不占版面
        QTimer::singleShot(3000, this, [this]() {
            if (avatarStatus_ != nullptr) avatarStatus_->clear();
        });
    }
}

void PersonalCenterPage::onResetAvatar() {
    if (session_ == nullptr || !session_->isLoggedIn()) return;
    QString error;
    if (!session_->clearAvatar(&error) && avatarStatus_ != nullptr) {
        avatarStatus_->setText(error);
    }
}

// ---------------------------------------------------------------------------
// 设置：开屏 / 记住账号 / 数据目录
// ---------------------------------------------------------------------------
void PersonalCenterPage::onSplashModeChanged(int index) {
    if (index < 0 || splashModeBox_ == nullptr) return;
    bool ok = false;
    const int raw = splashModeBox_->itemData(index).toInt(&ok);
    if (!ok) return;
    const auto mode = static_cast<AppSettings::SplashMode>(raw);
    AppSettings::setSplashMode(mode);
    refreshSettings();
    setStatus(splashStatus_,
              QStringLiteral("已保存 · %1，下次启动生效").arg(AppSettings::splashModeName(mode)),
              true);
    QTimer::singleShot(3200, this, [this]() {
        if (splashStatus_ != nullptr) splashStatus_->hide();
    });
}

void PersonalCenterPage::onPreviewSplash() {
    if (previewSplashBtn_ != nullptr) previewSplashBtn_->setEnabled(false);
    {
        // 无父窗口的栈上对象：run() 内部跑局部事件循环，结束后自己 hide。
        // 预览刻意不调用 noteSplashCompleted()，否则「首次启动」的机会会被预览吃掉。
        SplashScreen splash;
        splash.show();
        splash.run();
    }
    if (previewSplashBtn_ != nullptr) previewSplashBtn_->setEnabled(true);
    setStatus(splashStatus_, QStringLiteral("预览结束 · 不计入「首次启动」记录"), true);
}

void PersonalCenterPage::onResetSplashFirstRun() {
    AppSettings::resetSplashFirstRun();
    refreshSettings();
    setStatus(splashStatus_, QStringLiteral("已重置 · 下次启动会重新播放一次"), true);
}

void PersonalCenterPage::onUiScaleChanged(int index) {
    if (index < 0 || uiScaleBox_ == nullptr) return;
    bool ok = false;
    const int raw = uiScaleBox_->itemData(index).toInt(&ok);
    if (!ok) return;
    const auto scale = static_cast<AppSettings::UiScale>(raw);
    const double factor = AppSettings::uiScaleFactor(scale);

    AppSettings::setUiScale(scale);
    refreshSettings();
    const double running = runningUiScale();
    if (qFuzzyCompare(running, factor)) {
        setStatus(uiScaleStatus_,
                  QStringLiteral("当前就是 %1% · 无需重启")
                      .arg(static_cast<int>(factor * 100.0 + 0.5)),
                  true);
    } else {
        setStatus(uiScaleStatus_,
                  QStringLiteral("已保存 · 重启应用后按 %1% 显示")
                      .arg(static_cast<int>(factor * 100.0 + 0.5)),
                  true);
    }
    // 屏幕放不下的档位不拦着（可能只是这台机器是临时用的），但要当场说清楚后果
    const QString reason = scaleFitsReason(factor);
    if (!reason.isEmpty()) {
        setStatus(uiScaleStatus_, reason, false);
    }
}

void PersonalCenterPage::onThemeModeChanged(int index) {
    if (index < 0 || themeModeBox_ == nullptr) return;
    bool ok = false;
    const int raw = themeModeBox_->itemData(index).toInt(&ok);
    if (!ok) return;
    const auto mode = static_cast<AppSettings::ThemeMode>(raw);
    // 主题管理器会顺手把偏好写进 QSettings，这里不用再存一遍
    ThemeManager::instance().setMode(mode);
    refreshSettings();
    setStatus(settingsStatus_,
              QStringLiteral("已切换为%1主题 · 无需重启").arg(AppSettings::themeModeName(mode)),
              true);
}

void PersonalCenterPage::onRestartApp() {
    const QString exe = QCoreApplication::applicationFilePath();
    // 不带原命令行参数：重启走常规启动流程，记住的令牌仍在，会自动登录
    if (!QProcess::startDetached(exe, QStringList())) {
        setStatus(uiScaleStatus_,
                  QStringLiteral("重启失败 · 无法拉起 %1").arg(QDir::toNativeSeparators(exe)),
                  false);
        return;
    }
    QCoreApplication::quit();
}

void PersonalCenterPage::onToggleRemember(bool on) {
    if (session_ == nullptr) return;
    // 勾选状态与登录页的「记住账号」是同一个键：两处不各存一份，避免互相打脸
    session_->setRememberAccountOptIn(on);
    if (!on) {
        session_->forgetRememberedAccount();
        refreshSettings();
        setStatus(rememberStatus_, QStringLiteral("已关闭：本机不再保存免登录令牌"), true);
        return;
    }
    if (!session_->isLoggedIn()) {
        refreshSettings();
        setStatus(rememberStatus_, QStringLiteral("已勾选：下次登录页会默认记住这个账号"), true);
        return;
    }
    session_->rememberAccount();
    refreshSettings();
    if (session_->hasRememberedAccount()) {
        setStatus(rememberStatus_, QStringLiteral("已记住当前账号，下次启动自动登录"), true);
    } else {
        setStatus(rememberStatus_,
                  QStringLiteral("未能写入令牌：服务器未签发，或账号状态已变化"), false);
    }
}

void PersonalCenterPage::onClearRemembered() {
    if (session_ == nullptr) return;
    session_->forgetRememberedAccount();
    refreshSettings();
    setStatus(rememberStatus_,
              QStringLiteral("本机令牌已清除 · 下次启动需要重新登录（当前登录不受影响）"), true);
}

void PersonalCenterPage::onOpenDataDir() {
    QString dir = session_ != nullptr ? session_->usersPath() : QString();
    QDir target = dir.isEmpty() ? QDir(QDir::currentPath() + QStringLiteral("/data/users"))
                                : QDir(QFileInfo(dir).absolutePath());
    if (!target.exists()) QDir().mkpath(target.absolutePath());
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(target.absolutePath()))) {
        setStatus(settingsStatus_, QStringLiteral("打不开目录：%1").arg(target.absolutePath()),
                  false);
    }
}

void PersonalCenterPage::onResetSettings() {
    AppSettings::resetStartupPreferences();
    motion::setEnabled(AppSettings::motionEnabled());  // 默认开启
    // 恢复默认要把主题也拉回浅色（resetStartupPreferences 已经把键删了，
    // themeMode() 此时读到的就是默认值）
    ThemeManager::instance().setMode(AppSettings::themeMode());
    refreshSettings();
    setStatus(settingsStatus_,
              QStringLiteral("已恢复默认：开屏仅首次启动播放（下次启动会重新播放一次）、"
                             "界面缩放 100%、主题浅色"),
              true);
}

void PersonalCenterPage::onAddTag() {
    if (tagInput_ == nullptr || session_ == nullptr || !session_->isLoggedIn()) return;
    const QString tag = tagInput_->text().trimmed();
    if (tag.isEmpty()) return;
    if (tagList_->count() >= 12) {
        setStatus(profileStatus_, QStringLiteral("兴趣标签最多 12 个"), false);
        return;
    }
    for (int i = 0; i < tagList_->count(); ++i) {
        if (tagList_->item(i)->text() == tag) {
            setStatus(profileStatus_, QStringLiteral("「%1」已在画像中").arg(tag), false);
            tagInput_->clear();
            return;
        }
    }
    tagList_->addItem(tag);
    tagInput_->clear();
    onSaveTags();
}

void PersonalCenterPage::onSaveTags() {
    if (tagList_ == nullptr || session_ == nullptr) return;
    QStringList tags;
    for (int i = 0; i < tagList_->count(); ++i) {
        tags.append(tagList_->item(i)->text());
    }
    QString error;
    if (!session_->setInterests(tags, &error)) {
        setStatus(profileStatus_, QStringLiteral("保存失败：%1").arg(error), false);
        return;
    }
    setStatus(profileStatus_, QStringLiteral("已保存 %1 个标签，推荐页同步生效").arg(tags.size()),
              true);
}

void PersonalCenterPage::onRemoveTag(QListWidgetItem* item) {
    if (item == nullptr || tagList_ == nullptr) return;
    const QString removed = item->text();
    delete tagList_->takeItem(tagList_->row(item));
    onSaveTags();
    setStatus(profileStatus_, QStringLiteral("已移除「%1」").arg(removed), true);
}

// ---------------------------------------------------------------------------
// 改密
// ---------------------------------------------------------------------------
void PersonalCenterPage::onSavePassword() {
    if (session_ == nullptr) return;
    if (oldPwdInput_ == nullptr) return;
    if (pwdStatus_ != nullptr) pwdStatus_->hide();

    const QString oldPwd = oldPwdInput_->text();
    const QString newPwd = newPwdInput_->text();
    const QString confirm = confirmPwdInput_->text();
    if (oldPwd.isEmpty()) {
        setStatus(pwdStatus_, QStringLiteral("请输入原口令"), false);
        return;
    }
    if (newPwd.size() < ts::UserService::kMinPasswordLength) {
        setStatus(pwdStatus_,
                  QStringLiteral("新口令至少 %1 位")
                      .arg(ts::UserService::kMinPasswordLength),
                  false);
        return;
    }
    if (newPwd != confirm) {
        setStatus(pwdStatus_, QStringLiteral("两次输入的新口令不一致"), false);
        return;
    }
    if (newPwd == oldPwd) {
        setStatus(pwdStatus_, QStringLiteral("新口令不能与原口令相同"), false);
        return;
    }

    QString error;
    if (!session_->changePassword(oldPwd, newPwd, &error)) {
        setStatus(pwdStatus_, QStringLiteral("修改失败：%1").arg(error), false);
        return;
    }
    oldPwdInput_->clear();
    newPwdInput_->clear();
    confirmPwdInput_->clear();
    setStatus(pwdStatus_,
              session_->isRemoteBacked()
                  ? QStringLiteral("口令已同步更新到服务器，下次登录请使用新口令")
                  : QStringLiteral("口令已更新并写入磁盘，下次登录请使用新口令"),
              true);
}

// ---------------------------------------------------------------------------
// 管理员操作
// ---------------------------------------------------------------------------
void PersonalCenterPage::onPromote() {
    if (session_ == nullptr) return;
    const int uid = selectedAdminUid();
    if (uid < 0) {
        setStatus(adminStatus_, QStringLiteral("请先在表格中选中一个账号"), false);
        return;
    }
    QString error;
    if (!session_->setRole(uid, true, &error)) {
        setStatus(adminStatus_, QStringLiteral("操作失败：%1").arg(error), false);
        return;
    }
    setStatus(adminStatus_, QStringLiteral("uid=%1 已设为管理员").arg(uid), true);
    refresh();
}

void PersonalCenterPage::onDemote() {
    if (session_ == nullptr) return;
    const int uid = selectedAdminUid();
    if (uid < 0) {
        setStatus(adminStatus_, QStringLiteral("请先在表格中选中一个账号"), false);
        return;
    }
    if (uid == session_->currentUid()) {
        setStatus(adminStatus_, QStringLiteral("不能把自己降级，请让另一位管理员操作"), false);
        return;
    }
    QString error;
    if (!session_->setRole(uid, false, &error)) {
        setStatus(adminStatus_, QStringLiteral("操作失败：%1").arg(error), false);
        return;
    }
    setStatus(adminStatus_, QStringLiteral("uid=%1 已降为普通用户").arg(uid), true);
    refresh();
}

void PersonalCenterPage::onResetPassword() {
    if (session_ == nullptr) return;
    const int uid = selectedAdminUid();
    if (uid < 0) {
        setStatus(adminStatus_, QStringLiteral("请先在表格中选中一个账号"), false);
        return;
    }
    bool ok = false;
    const QString password = QInputDialog::getText(
        this, QStringLiteral("重置口令"),
        QStringLiteral("为 uid=%1 设置新口令（至少 6 位）：").arg(uid), QLineEdit::Password,
        QString(), &ok);
    if (!ok) return;
    QString error;
    if (!session_->resetPasswordFor(uid, password, &error)) {
        setStatus(adminStatus_, QStringLiteral("重置失败：%1").arg(error), false);
        return;
    }
    setStatus(adminStatus_, QStringLiteral("uid=%1 的口令已重置，请线下告知本人").arg(uid), true);
}

void PersonalCenterPage::onDeleteUser() {
    if (session_ == nullptr) return;
    const int uid = selectedAdminUid();
    if (uid < 0) {
        setStatus(adminStatus_, QStringLiteral("请先在表格中选中一个账号"), false);
        return;
    }
    if (uid == session_->currentUid()) {
        setStatus(adminStatus_, QStringLiteral("不能删除当前登录的账号"), false);
        return;
    }
    const ts::UserRecord* target = session_->service()->findByUid(uid);
    if (target == nullptr) return;
    const QString name = toQt(target->name);
    const auto answer = QMessageBox::question(
        this, QStringLiteral("删除账号"),
        QStringLiteral("确定删除账号「%1」（uid=%2）吗？\n\n它的兴趣画像、收藏与足迹会一并删除，"
                       "且不可恢复。")
            .arg(name)
            .arg(uid),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;

    QString error;
    if (!session_->removeUser(uid, &error)) {
        setStatus(adminStatus_, QStringLiteral("删除失败：%1").arg(error), false);
        return;
    }
    setStatus(adminStatus_,
              session_->isRemoteBacked()
                  ? QStringLiteral("已从服务器删除账号「%1」").arg(name)
                  : QStringLiteral("已删除账号「%1」并同步 users.csv").arg(name),
              true);
    refresh();
}

}  // namespace travel::ui
