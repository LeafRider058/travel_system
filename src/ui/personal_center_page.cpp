// src/ui/personal_center_page.cpp
#include "personal_center_page.h"

#include <QAbstractItemView>
#include <QFileDialog>
#include <QFont>
#include <QFrame>
#include <QGroupBox>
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
#include <QPushButton>
#include <QScrollArea>
#include <QSize>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "app_icons.h"
#include "app_theme.h"
#include "services/user_service.h"
#include "storage/attraction_catalog.h"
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

void applyReadOnlyTable(QTableWidget* table, const QStringList& headers) {
    table->setColumnCount(headers.size());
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
    stack_->addWidget(loggedOutPage_);
    stack_->addWidget(loggedInPage_);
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
    heroLayout->addWidget(logoutBtn, 0, Qt::AlignTop);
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
// 刷新
// ---------------------------------------------------------------------------
void PersonalCenterPage::refresh() {
    if (stack_ == nullptr || session_ == nullptr) return;
    const bool loggedIn = session_->isLoggedIn();
    stack_->setCurrentWidget(loggedIn ? loggedInPage_ : loggedOutPage_);
    if (!loggedIn) return;

    refreshHeader();
    refreshLists();
    refreshAdminTable();
    refreshAdminAvailability();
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
                            .arg(admin ? QStringLiteral(" · 可管理全部账号") : QString()));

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
            ? QStringLiteral("当前账号由服务器托管：口令在服务端校验与保存，本地无法修改。")
            : QStringLiteral("改密后会按「新口令 + 新盐」重算摘要并立即写盘；旧口令当场失效。"));
        pwdHint_->setStyleSheet(remote
            ? QStringLiteral("color:#9a3412; font-size:12px;")
            : QStringLiteral("color:#64748b; font-size:12px;"));
    }
    for (QLineEdit* input : {oldPwdInput_, newPwdInput_, confirmPwdInput_}) {
        if (input != nullptr) input->setEnabled(!remote);
    }
    if (savePwdBtn_ != nullptr) savePwdBtn_->setEnabled(!remote);

    if (adminGuardLabel_ != nullptr) {
        adminGuardLabel_->setVisible(!admin || remote);
        adminGuardLabel_->setText(
            remote ? QStringLiteral("账号表由服务器托管：角色与口令请在服务端管理。"
                                    "本地只能同步兴趣画像、收藏与足迹。")
                   : QStringLiteral("当前账号是普通用户：可以查看账号列表，但提升角色、"
                                    "重置口令与删除账号需要管理员权限。"));
    }
    for (QPushButton* button : {promoteBtn_, demoteBtn_, resetPwdBtn_, deleteBtn_}) {
        if (button != nullptr) button->setEnabled(admin && !remote);
    }
    if ((!admin || remote) && adminStatus_ != nullptr) adminStatus_->hide();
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
    setStatus(pwdStatus_, QStringLiteral("口令已更新并写入磁盘，下次登录请使用新口令"), true);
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
    setStatus(adminStatus_, QStringLiteral("已删除账号「%1」并同步 users.csv").arg(name), true);
    refresh();
}

}  // namespace travel::ui
