// src/ui/community_hub_page.cpp
#include "community_hub_page.h"

#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QHideEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

#include "app_icons.h"
#include "app_theme.h"
#include "community_art_widgets.h"
#include "diary_art_widgets.h"
#include "emoji_picker.h"
#include "local_backend.h"
#include "services/user_service.h"
#include "motion.h"
#include "theme.h"
#include "user_session.h"

namespace travel::ui {

namespace {

void clearLayout(QLayout* layout) {
    if (!layout) return;
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        } else if (QLayout* child = item->layout()) {
            clearLayout(child);
        }
        delete item;
    }
}

const QStringList& quickIcebreakers() {
    static const QStringList kList = {
        QStringLiteral("👋 你好，在旅友广场看到你，交个旅行同好呀！"),
        QStringLiteral("📸 看到你的旅行兴趣很棒，最近有什么私藏景点推荐吗？"),
        QStringLiteral("🗺️ 嗨！请问你的行程路线一般怎么规划呀？"),
        QStringLiteral("✨ 谢谢你的互动，祝旅途愉快！"),
    };
    return kList;
}

}  // namespace

CommunityHubPage::CommunityHubPage(UserSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("CommunityHubRoot"));
    ThemeManager::instance().setSheet(
        this, QStringLiteral("QWidget#CommunityHubRoot { background-color:%1; }")
                  .arg(QString::fromUtf8(bg::kCanvas)));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 14, 20, 16);
    root->setSpacing(12);

    // 1. 顶部艺术化星轨横幅
    heroHeader_ = new SocialHeroHeader(this);
    applyCardShadow(heroHeader_, 20, 5, 24);
    connect(heroHeader_, &SocialHeroHeader::switchServerClicked, this,
            &CommunityHubPage::onSwitchServer);
    connect(heroHeader_, &SocialHeroHeader::openWebClicked, this,
            &CommunityHubPage::onOpenWebCommunity);
    connect(heroHeader_, &SocialHeroHeader::refreshClicked, this, &CommunityHubPage::refreshAll);
    root->addWidget(heroHeader_);

    // 2. 主流社交分段切换条 + 访客登录快捷条
    auto* navRow = new QHBoxLayout();
    navRow->setSpacing(12);

    segmentBar_ = new SocialSegmentBar(this);
    connect(segmentBar_, &SocialSegmentBar::currentChanged, this, [this](int index) {
        motion::switchStack(mainStack_, index, motion::Axis::Horizontal);
        if (index == 1) {
            refreshConversations(false);
        }
    });
    navRow->addWidget(segmentBar_);
    navRow->addStretch(1);

    guestHintBar_ = new QFrame(this);
    ThemeManager::instance().setSheet(
        guestHintBar_, QStringLiteral(
                           "QFrame { background:#EFF6FF; border:1px solid #BFDBFE; "
                           "border-radius:11px; }"));
    auto* guestLay = new QHBoxLayout(guestHintBar_);
    guestLay->setContentsMargins(12, 5, 8, 5);
    guestLay->setSpacing(10);
    auto* guestText = new QLabel(QStringLiteral("登录后即可关注旅友、互动点赞并开启实时私信"), guestHintBar_);
    ThemeManager::instance().setSheet(
        guestText, QStringLiteral("QLabel { color:#1E40AF; font-size:12px; font-weight:600; "
                                  "background:transparent; border:none; }"));
    auto* loginNowBtn = new QPushButton(QStringLiteral("立即登录"), guestHintBar_);
    loginNowBtn->setCursor(Qt::PointingHandCursor);
    loginNowBtn->setFixedHeight(26);
    ThemeManager::instance().setSheet(
        loginNowBtn, QStringLiteral(
                         "QPushButton { background:#2563EB; color:#FFFFFF; border:none; "
                         "border-radius:13px; min-height:24px; max-height:26px; padding:0px 12px; "
                         "font-size:11.5px; font-weight:700; }"
                         "QPushButton:hover { background:#1D4ED8; }"));
    connect(loginNowBtn, &QPushButton::clicked, this, &CommunityHubPage::loginRequested);
    guestLay->addWidget(guestText);
    guestLay->addWidget(loginNowBtn);
    guestHintBar_->setVisible(session_ == nullptr || !session_->isLoggedIn());
    navRow->addWidget(guestHintBar_);

    root->addLayout(navRow);

    // 3. 主内容区（发现旅友 / 消息私信）
    mainStack_ = new QStackedWidget(this);
    mainStack_->addWidget(createDiscoverPage());
    mainStack_->addWidget(createMessagesPage());
    root->addWidget(mainStack_, 1);

    if (session_ != nullptr) {
        connect(session_, &UserSession::currentUserChanged, this, [this](int) {
            if (guestHintBar_ != nullptr) {
                guestHintBar_->setVisible(!session_->isLoggedIn());
            }
            activePeerUid_ = 0;
            activePeerName_.clear();
            lastRenderedChatSig_.clear();
            if (chatPaneStack_ != nullptr) chatPaneStack_->setCurrentIndex(0);
            if (isVisible()) refreshAll();
        });
        connect(session_, &UserSession::remoteBackendChanged, this,
                [this](bool, const QString&) {
                    if (isVisible()) refreshAll();
                });
        connect(session_, &UserSession::profileChanged, this, [this](int) {
            if (isVisible()) rebuildTravelerGrid();
        });
    }

    syncNam_ = new QNetworkAccessManager(this);
    liveSyncTimer_ = new QTimer(this);
    liveSyncTimer_->setInterval(2500);
    connect(liveSyncTimer_, &QTimer::timeout, this, &CommunityHubPage::pollLiveSync);
}

void CommunityHubPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (liveSyncTimer_ != nullptr && !liveSyncTimer_->isActive()) {
        liveSyncTimer_->start();
    }
}

void CommunityHubPage::hideEvent(QHideEvent* event) {
    if (liveSyncTimer_ != nullptr && liveSyncTimer_->isActive()) {
        liveSyncTimer_->stop();
    }
    QWidget::hideEvent(event);
}

void CommunityHubPage::showMessagesTab() {
    if (segmentBar_ != nullptr) {
        segmentBar_->setCurrentIndex(1, false);
    }
    if (mainStack_ != nullptr) {
        mainStack_->setCurrentIndex(1);
    }
    refreshConversations(false);
}

QWidget* CommunityHubPage::createDiscoverPage() {
    auto* page = new QWidget(this);
    auto* root = new QHBoxLayout(page);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    // ---- 左侧主发现流 ----
    auto* leftCol = new QVBoxLayout();
    leftCol->setContentsMargins(0, 0, 0, 0);
    leftCol->setSpacing(10);

    // 搜索 + 筛选 + 排序工具卡片
    auto* toolbarCard = new QFrame(page);
    ThemeManager::instance().setSheet(
        toolbarCard, QStringLiteral("QFrame { background:#FFFFFF; border:1px solid #E2E8F0; "
                                    "border-radius:14px; }"));
    auto* toolLay = new QVBoxLayout(toolbarCard);
    toolLay->setContentsMargins(14, 11, 14, 11);
    toolLay->setSpacing(9);

    auto* searchRow = new QHBoxLayout();
    searchRow->setSpacing(8);

    searchInput_ = new QLineEdit(toolbarCard);
    searchInput_->setPlaceholderText(
        QStringLiteral("搜索旅友昵称、UID 或旅行兴趣标签（如：山、湖泊、博物馆、摄影）..."));
    searchInput_->setClearButtonEnabled(true);
    searchInput_->setFixedHeight(36);
    searchInput_->addAction(QIcon(makeSocialIconPixmap(SocialIconKind::Search, 15, QColor("#64748B"))),
                            QLineEdit::LeadingPosition);
    ThemeManager::instance().setSheet(
        searchInput_, QStringLiteral(
                          "QLineEdit { background:#F8FAFC; color:#0F172A; border:1px solid #CBD5E1; "
                          "border-radius:18px; padding:0px 14px; font-size:13px; }"
                          "QLineEdit:focus { background:#FFFFFF; border:1.5px solid #2563EB; }"));

    searchDebounceTimer_ = new QTimer(this);
    searchDebounceTimer_->setSingleShot(true);
    searchDebounceTimer_->setInterval(260);
    connect(searchDebounceTimer_, &QTimer::timeout, this, [this]() { refreshTravelers(false); });
    connect(searchInput_, &QLineEdit::textChanged, this, [this]() { searchDebounceTimer_->start(); });
    connect(searchInput_, &QLineEdit::returnPressed, this, [this]() {
        searchDebounceTimer_->stop();
        refreshTravelers(true);
    });

    sortCombo_ = new QComboBox(toolbarCard);
    sortCombo_->setFixedHeight(36);
    sortCombo_->setMinimumWidth(116);
    sortCombo_->addItem(QStringLiteral("综合推荐"));
    sortCombo_->addItem(QStringLiteral("粉丝最多"));
    sortCombo_->addItem(QStringLiteral("近期活跃"));
    ThemeManager::instance().setSheet(
        sortCombo_, QStringLiteral(
                        "QComboBox { background:#F8FAFC; color:#334155; border:1px solid #CBD5E1; "
                        "border-radius:18px; padding:0px 14px; font-size:12px; font-weight:600; }"
                        "QComboBox:hover { border-color:#60A5FA; }"));
    connect(sortCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        activeSort_ = static_cast<DiscoverSort>(std::clamp(idx, 0, 2));
        rebuildTravelerGrid();
    });

    searchRow->addWidget(searchInput_, 1);
    searchRow->addWidget(sortCombo_);
    toolLay->addLayout(searchRow);

    // 智能筛选胶囊行
    auto* chipRow = new QHBoxLayout();
    chipRow->setSpacing(8);
    const QString chipQss = QStringLiteral(
        "QPushButton { background:#F1F5F9; color:#475569; border:1px solid transparent; "
        "border-radius:14px; min-height:26px; max-height:28px; padding:0px 12px; "
        "font-size:12px; font-weight:600; }"
        "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"
        "QPushButton:checked { background:#EFF6FF; color:#1D4ED8; border:1px solid #93C5FD; "
        "font-weight:700; }");

    auto makeChip = [&](const QString& text, DiscoverFilter filter) {
        auto* btn = new QPushButton(text, toolbarCard);
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        ThemeManager::instance().setSheet(btn, chipQss);
        connect(btn, &QPushButton::clicked, this, [this, filter]() {
            activeFilter_ = filter;
            filterAllBtn_->setChecked(filter == DiscoverFilter::All);
            filterFollowingBtn_->setChecked(filter == DiscoverFilter::Following);
            filterSharedBtn_->setChecked(filter == DiscoverFilter::SharedInterests);
            filterActiveBtn_->setChecked(filter == DiscoverFilter::ActiveCreators);
            rebuildTravelerGrid();
        });
        return btn;
    };

    filterAllBtn_ = makeChip(QStringLiteral("全部旅友"), DiscoverFilter::All);
    filterFollowingBtn_ = makeChip(QStringLiteral("我关注的"), DiscoverFilter::Following);
    filterSharedBtn_ = makeChip(QStringLiteral("同好推荐"), DiscoverFilter::SharedInterests);
    filterActiveBtn_ = makeChip(QStringLiteral("活跃创作者"), DiscoverFilter::ActiveCreators);
    filterAllBtn_->setChecked(true);

    chipRow->addWidget(filterAllBtn_);
    chipRow->addWidget(filterFollowingBtn_);
    chipRow->addWidget(filterSharedBtn_);
    chipRow->addWidget(filterActiveBtn_);
    chipRow->addStretch(1);
    toolLay->addLayout(chipRow);

    leftCol->addWidget(toolbarCard);

    // 卡片瀑布网格滚动区
    cardsScroll_ = new QScrollArea(page);
    cardsScroll_->setWidgetResizable(true);
    cardsScroll_->setFrameShape(QFrame::NoFrame);
    cardsScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ThemeManager::instance().setSheet(
        cardsScroll_, QStringLiteral("QScrollArea { background:transparent; border:none; }"));

    cardsHost_ = new QWidget(cardsScroll_);
    ThemeManager::instance().setSheet(
        cardsHost_, QStringLiteral("QWidget { background:transparent; }"));
    cardsGrid_ = new QGridLayout(cardsHost_);
    cardsGrid_->setContentsMargins(2, 2, 6, 12);
    cardsGrid_->setHorizontalSpacing(12);
    cardsGrid_->setVerticalSpacing(12);
    cardsGrid_->setAlignment(Qt::AlignTop);
    cardsScroll_->setWidget(cardsHost_);
    leftCol->addWidget(cardsScroll_, 1);

    root->addLayout(leftCol, 1);

    // ---- 右侧页内主页抽屉 ----
    profilePanel_ = new TravelerProfilePanel(page);
    connect(profilePanel_, &TravelerProfilePanel::closeRequested, this, [this]() {
        profileDrawerClosedByUser_ = true;
        profilePanel_->setVisible(false);
        rebuildTravelerGrid();
    });
    connect(profilePanel_, &TravelerProfilePanel::followToggled, this,
            [this](int uid, bool) { handleToggleFollow(uid); });
    connect(profilePanel_, &TravelerProfilePanel::startChatRequested, this,
            [this](int uid, const QString& name) { handleStartChat(uid, name); });
    root->addWidget(profilePanel_);

    return page;
}

QWidget* CommunityHubPage::createMessagesPage() {
    auto* page = new QFrame(this);
    ThemeManager::instance().setSheet(
        page, QStringLiteral("QFrame { background:#FFFFFF; border:1px solid #E2E8F0; "
                             "border-radius:14px; }"));
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* splitter = new QSplitter(Qt::Horizontal, page);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(1);
    ThemeManager::instance().setSheet(
        splitter, QStringLiteral("QSplitter::handle { background:#E2E8F0; }"));

    // ================= 左侧：微信风会话列表 =================
    auto* leftBox = new QWidget(splitter);
    leftBox->setMinimumWidth(268);
    auto* leftLay = new QVBoxLayout(leftBox);
    leftLay->setContentsMargins(12, 12, 12, 12);
    leftLay->setSpacing(9);

    auto* leftHead = new QHBoxLayout();
    leftHead->setSpacing(6);
    auto* leftTitle = new QLabel(QStringLiteral("私信与互动"), leftBox);
    ThemeManager::instance().setSheet(
        leftTitle, QStringLiteral("QLabel { color:#0F172A; font-size:15px; font-weight:800; "
                                  "background:transparent; border:none; }"));

    auto* newChatBtn = new QPushButton(QStringLiteral("找旅友"), leftBox);
    newChatBtn->setCursor(Qt::PointingHandCursor);
    newChatBtn->setFixedHeight(26);
    newChatBtn->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Plus, 12, QColor("#1D4ED8"))));
    newChatBtn->setIconSize(QSize(12, 12));
    ThemeManager::instance().setSheet(
        newChatBtn, QStringLiteral(
                        "QPushButton { background:#EFF6FF; color:#1D4ED8; border:1px solid #BFDBFE; "
                        "border-radius:13px; min-height:24px; max-height:26px; padding:0px 10px; "
                        "font-size:11.5px; font-weight:700; }"
                        "QPushButton:hover { background:#DBEAFE; }"));
    connect(newChatBtn, &QPushButton::clicked, this, [this]() {
        if (segmentBar_ != nullptr) segmentBar_->setCurrentIndex(0, true);
    });

    leftHead->addWidget(leftTitle);
    leftHead->addStretch(1);
    leftHead->addWidget(newChatBtn);
    leftLay->addLayout(leftHead);

    // 会话检索框
    convSearchInput_ = new QLineEdit(leftBox);
    convSearchInput_->setPlaceholderText(QStringLiteral("搜索联系人或消息内容..."));
    convSearchInput_->setClearButtonEnabled(true);
    convSearchInput_->setFixedHeight(32);
    convSearchInput_->addAction(
        QIcon(makeSocialIconPixmap(SocialIconKind::Search, 14, QColor("#94A3B8"))),
        QLineEdit::LeadingPosition);
    ThemeManager::instance().setSheet(
        convSearchInput_, QStringLiteral(
                              "QLineEdit { background:#F8FAFC; color:#0F172A; "
                              "border:1px solid #E2E8F0; border-radius:16px; "
                              "padding:0px 12px; font-size:12px; }"
                              "QLineEdit:focus { background:#FFFFFF; border-color:#3B82F6; }"));
    connect(convSearchInput_, &QLineEdit::textChanged, this, [this]() { syncConversationUi(); });
    leftLay->addWidget(convSearchInput_);

    // 全部 / 仅看未读 切换行
    auto* convFilterRow = new QHBoxLayout();
    convFilterRow->setSpacing(6);
    const QString miniTabQss = QStringLiteral(
        "QPushButton { background:#F1F5F9; color:#64748B; border:none; border-radius:11px; "
        "min-height:22px; max-height:24px; padding:0px 10px; font-size:11px; font-weight:700; }"
        "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"
        "QPushButton:checked { background:#EFF6FF; color:#1D4ED8; }");
    convAllBtn_ = new QPushButton(QStringLiteral("全部消息"), leftBox);
    convAllBtn_->setCheckable(true);
    convAllBtn_->setChecked(true);
    convAllBtn_->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().setSheet(convAllBtn_, miniTabQss);

    convUnreadBtn_ = new QPushButton(QStringLiteral("未读"), leftBox);
    convUnreadBtn_->setCheckable(true);
    convUnreadBtn_->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().setSheet(convUnreadBtn_, miniTabQss);

    connect(convAllBtn_, &QPushButton::clicked, this, [this]() {
        convUnreadOnly_ = false;
        convAllBtn_->setChecked(true);
        convUnreadBtn_->setChecked(false);
        syncConversationUi();
    });
    connect(convUnreadBtn_, &QPushButton::clicked, this, [this]() {
        convUnreadOnly_ = true;
        convAllBtn_->setChecked(false);
        convUnreadBtn_->setChecked(true);
        syncConversationUi();
    });

    auto* refConvBtn = new QPushButton(leftBox);
    refConvBtn->setCursor(Qt::PointingHandCursor);
    refConvBtn->setFixedSize(24, 24);
    refConvBtn->setToolTip(QStringLiteral("刷新会话列表"));
    refConvBtn->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Refresh, 13, QColor("#64748B"))));
    refConvBtn->setIconSize(QSize(13, 13));
    ThemeManager::instance().setSheet(
        refConvBtn, QStringLiteral(
                        "QPushButton { background:transparent; border:none; border-radius:12px; "
                        "min-height:22px; max-height:24px; padding:0px; }"
                        "QPushButton:hover { background:#F1F5F9; }"));
    connect(refConvBtn, &QPushButton::clicked, this, [this]() { refreshConversations(true); });

    convFilterRow->addWidget(convAllBtn_, 0, Qt::AlignVCenter);
    convFilterRow->addWidget(convUnreadBtn_, 0, Qt::AlignVCenter);
    convFilterRow->addStretch(1);
    convFilterRow->addWidget(refConvBtn, 0, Qt::AlignVCenter);
    leftLay->addLayout(convFilterRow);

    // 会话滚动区
    convScroll_ = new QScrollArea(leftBox);
    convScroll_->setWidgetResizable(true);
    convScroll_->setFrameShape(QFrame::NoFrame);
    ThemeManager::instance().setSheet(
        convScroll_, QStringLiteral("QScrollArea { background:transparent; border:none; }"));

    auto* convHost = new QWidget(convScroll_);
    ThemeManager::instance().setSheet(
        convHost, QStringLiteral("QWidget { background:transparent; }"));
    convListLayout_ = new QVBoxLayout(convHost);
    convListLayout_->setContentsMargins(0, 2, 2, 8);
    convListLayout_->setSpacing(4);
    convListLayout_->setAlignment(Qt::AlignTop);
    convScroll_->setWidget(convHost);
    leftLay->addWidget(convScroll_, 1);

    // ================= 右侧：现代 IM 聊天气泡窗 =================
    chatPaneStack_ = new QStackedWidget(splitter);

    // Page 0: 空会话引导态
    auto* emptyChat = new QWidget(chatPaneStack_);
    ThemeManager::instance().setSheet(
        emptyChat, QStringLiteral("QWidget { background:#F8FAFC; }"));
    auto* emptyLay = new QVBoxLayout(emptyChat);
    emptyLay->setContentsMargins(32, 32, 32, 32);
    emptyLay->setSpacing(12);
    emptyLay->addStretch(1);

    auto* emIcon = new QLabel(emptyChat);
    emIcon->setAlignment(Qt::AlignCenter);
    emIcon->setPixmap(makeSocialIconPixmap(SocialIconKind::Message, 54, QColor("#94A3B8")));
    auto* emTitle = new QLabel(QStringLiteral("随时开启一段旅途对话"), emptyChat);
    emTitle->setAlignment(Qt::AlignCenter);
    ThemeManager::instance().setSheet(
        emTitle, QStringLiteral("QLabel { color:#1E293B; font-size:16px; font-weight:800; "
                                "background:transparent; border:none; }"));
    auto* emSub = new QLabel(
        QStringLiteral("从左侧选择会话查看实时私信与互动提醒，或前往「发现旅友」寻找同行伙伴"),
        emptyChat);
    emSub->setAlignment(Qt::AlignCenter);
    emSub->setWordWrap(true);
    ThemeManager::instance().setSheet(
        emSub, QStringLiteral("QLabel { color:#64748B; font-size:12.5px; "
                              "background:transparent; border:none; }"));

    auto* goDiscoverBtn = new QPushButton(QStringLiteral("去发现旅友广场"), emptyChat);
    goDiscoverBtn->setCursor(Qt::PointingHandCursor);
    goDiscoverBtn->setFixedHeight(36);
    ThemeManager::instance().setSheet(
        goDiscoverBtn, QStringLiteral(
                           "QPushButton { background:#2563EB; color:#FFFFFF; border:none; "
                           "border-radius:18px; min-height:34px; max-height:36px; padding:0px 20px; "
                           "font-size:12.5px; font-weight:700; }"
                           "QPushButton:hover { background:#1D4ED8; }"));
    connect(goDiscoverBtn, &QPushButton::clicked, this, [this]() {
        if (segmentBar_ != nullptr) segmentBar_->setCurrentIndex(0, true);
    });

    emptyLay->addWidget(emIcon);
    emptyLay->addWidget(emTitle);
    emptyLay->addWidget(emSub);
    emptyLay->addWidget(goDiscoverBtn, 0, Qt::AlignCenter);
    emptyLay->addStretch(2);
    chatPaneStack_->addWidget(emptyChat);

    // Page 1: 活跃对话窗
    auto* activeChat = new QWidget(chatPaneStack_);
    auto* chatVBox = new QVBoxLayout(activeChat);
    chatVBox->setContentsMargins(0, 0, 0, 0);
    chatVBox->setSpacing(0);

    // 聊天顶栏
    auto* chatHead = new QFrame(activeChat);
    chatHead->setFixedHeight(60);
    ThemeManager::instance().setSheet(
        chatHead, QStringLiteral("QFrame { background:#FFFFFF; border:none; "
                                 "border-bottom:1px solid #E2E8F0; }"));
    auto* headRow = new QHBoxLayout(chatHead);
    headRow->setContentsMargins(16, 8, 16, 8);
    headRow->setSpacing(10);

    chatPeerAvatar_ = new QLabel(chatHead);
    chatPeerAvatar_->setFixedSize(38, 38);

    auto* peerCol = new QVBoxLayout();
    peerCol->setSpacing(2);
    chatPeerName_ = new ElidedLabel(QString(), chatHead);
    ThemeManager::instance().setSheet(
        chatPeerName_, QStringLiteral("QLabel { color:#0F172A; font-size:14.5px; font-weight:800; "
                                      "background:transparent; border:none; }"));
    chatPeerSub_ = new QLabel(chatHead);
    ThemeManager::instance().setSheet(
        chatPeerSub_, QStringLiteral("QLabel { color:#64748B; font-size:11.5px; "
                                     "background:transparent; border:none; }"));
    peerCol->addWidget(chatPeerName_);
    peerCol->addWidget(chatPeerSub_);

    chatFollowBtn_ = new FollowPillButton(chatHead);
    chatFollowBtn_->setCompact(true);
    connect(chatFollowBtn_, &QAbstractButton::clicked, this, [this]() {
        if (activePeerUid_ > 0) handleToggleFollow(activePeerUid_);
    });

    chatProfileBtn_ = new QPushButton(QStringLiteral("TA 的主页"), chatHead);
    chatProfileBtn_->setCursor(Qt::PointingHandCursor);
    chatProfileBtn_->setFixedHeight(28);
    ThemeManager::instance().setSheet(
        chatProfileBtn_, QStringLiteral(
                             "QPushButton { background:#F1F5F9; color:#334155; "
                             "border:1px solid #E2E8F0; border-radius:14px; "
                             "min-height:26px; max-height:28px; padding:0px 12px; "
                             "font-size:11.5px; font-weight:700; }"
                             "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"));
    connect(chatProfileBtn_, &QPushButton::clicked, this, [this]() {
        if (activePeerUid_ <= 0) return;
        profileDrawerClosedByUser_ = false;
        if (segmentBar_ != nullptr) segmentBar_->setCurrentIndex(0, true);
        openProfileInDrawer(activePeerUid_);
    });

    headRow->addWidget(chatPeerAvatar_);
    headRow->addLayout(peerCol, 1);
    headRow->addWidget(chatFollowBtn_);
    headRow->addWidget(chatProfileBtn_);
    chatVBox->addWidget(chatHead);

    // 消息气泡流滚动区
    chatScroll_ = new QScrollArea(activeChat);
    chatScroll_->setWidgetResizable(true);
    chatScroll_->setFrameShape(QFrame::NoFrame);
    ThemeManager::instance().setSheet(
        chatScroll_, QStringLiteral("QScrollArea { background:#F8FAFC; border:none; }"));

    chatStreamHost_ = new QWidget(chatScroll_);
    ThemeManager::instance().setSheet(
        chatStreamHost_, QStringLiteral("QWidget { background:#F8FAFC; }"));
    chatStreamLayout_ = new QVBoxLayout(chatStreamHost_);
    chatStreamLayout_->setContentsMargins(14, 14, 14, 16);
    chatStreamLayout_->setSpacing(8);
    chatStreamLayout_->setAlignment(Qt::AlignTop);
    chatScroll_->setWidget(chatStreamHost_);
    chatVBox->addWidget(chatScroll_, 1);

    // 微信风底部输入区
    auto* composerBox = new QFrame(activeChat);
    ThemeManager::instance().setSheet(
        composerBox, QStringLiteral("QFrame { background:#FFFFFF; border:none; "
                                    "border-top:1px solid #E2E8F0; }"));
    auto* compLay = new QVBoxLayout(composerBox);
    compLay->setContentsMargins(14, 8, 14, 12);
    compLay->setSpacing(6);

    // 输入工具栏（表情 + 快捷打招呼 + 键位提示）
    auto* compToolRow = new QHBoxLayout();
    compToolRow->setSpacing(8);

    msgInput_ = new ChatComposerEdit(composerBox);
    ThemeManager::instance().setSheet(
        msgInput_, QStringLiteral(
                       "QPlainTextEdit { background:transparent; color:#0F172A; border:none; "
                       "font-size:13px; padding:2px 0px; }"));
    connect(msgInput_, &ChatComposerEdit::sendRequested, this, &CommunityHubPage::onSendMessage);
    connect(msgInput_, &QPlainTextEdit::textChanged, this, [this]() {
        updateSendButtonVisual();
    });

    emojiBtn_ = createEmojiPickerButton(msgInput_, composerBox, 28);
    emojiBtn_->setFixedSize(32, 28);

    quickReplyBtn_ = new QPushButton(QStringLiteral("快捷打招呼"), composerBox);
    quickReplyBtn_->setCursor(Qt::PointingHandCursor);
    quickReplyBtn_->setFixedHeight(28);
    quickReplyBtn_->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Bolt, 13, QColor("#D97706"))));
    quickReplyBtn_->setIconSize(QSize(13, 13));
    ThemeManager::instance().setSheet(
        quickReplyBtn_, QStringLiteral(
                            "QPushButton { background:#FFFBEB; color:#B45309; "
                            "border:1px solid #FDE68A; border-radius:9px; "
                            "min-height:26px; max-height:28px; padding:0px 10px; "
                            "font-size:11.5px; font-weight:700; }"
                            "QPushButton:hover { background:#FEF3C7; }"));
    connect(quickReplyBtn_, &QPushButton::clicked, this, [this]() {
        QMenu menu(this);
        for (const QString& phrase : quickIcebreakers()) {
            menu.addAction(phrase, this, [this, phrase]() {
                if (msgInput_ != nullptr) {
                    msgInput_->insertPlainText(phrase);
                    msgInput_->setFocus();
                }
            });
        }
        menu.exec(quickReplyBtn_->mapToGlobal(QPoint(0, -menu.sizeHint().height() - 4)));
    });

    auto* shortcutHint = new QLabel(QStringLiteral("Enter 发送 · Shift+Enter 换行"), composerBox);
    ThemeManager::instance().setSheet(
        shortcutHint, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                                     "background:transparent; border:none; }"));

    compToolRow->addWidget(emojiBtn_);
    compToolRow->addWidget(quickReplyBtn_);
    compToolRow->addStretch(1);
    compToolRow->addWidget(shortcutHint);
    compLay->addLayout(compToolRow);

    // 多行输入 + 发送按钮
    auto* inputRow = new QHBoxLayout();
    inputRow->setSpacing(10);
    inputRow->addWidget(msgInput_, 1);

    sendBtn_ = new QPushButton(QStringLiteral("发送"), composerBox);
    sendBtn_->setCursor(Qt::PointingHandCursor);
    sendBtn_->setFixedSize(88, 36);
    sendBtn_->setIconSize(QSize(14, 14));
    sendBtn_->setEnabled(false);
    ThemeManager::instance().setSheet(
        sendBtn_, QStringLiteral(
                      "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
                      "stop:0 #2563EB, stop:1 #3B82F6); color:#FFFFFF; border:none; "
                      "border-radius:18px; min-height:34px; max-height:36px; "
                      "font-size:12.5px; font-weight:800; }"
                      "QPushButton:hover { background:#1D4ED8; }"
                      "QPushButton:disabled { background:#E2E8F0; color:#64748B; "
                      "border:1px solid #CBD5E1; }"));
    updateSendButtonVisual();
    connect(sendBtn_, &QPushButton::clicked, this, &CommunityHubPage::onSendMessage);
    inputRow->addWidget(sendBtn_, 0, Qt::AlignBottom);
    compLay->addLayout(inputRow);

    chatVBox->addWidget(composerBox);
    chatPaneStack_->addWidget(activeChat);
    chatPaneStack_->setCurrentIndex(0);

    splitter->addWidget(leftBox);
    splitter->addWidget(chatPaneStack_);
    splitter->setSizes({304, 720});
    layout->addWidget(splitter);
    return page;
}

bool CommunityHubPage::ensureOnline(travel::net::RemoteStore** outStore, QString* outErr) const {
    if (session_ == nullptr || !session_->isRemoteBacked() || session_->remoteStore() == nullptr) {
        if (outErr != nullptr) {
            *outErr = QStringLiteral("尚未连接平台服务器，请点击右上角「切换节点」连接");
        }
        return false;
    }
    auto* store = session_->remoteStore();
    if (session_->isLoggedIn()) store->setSessionUid(session_->currentUid());
    if (outStore != nullptr) *outStore = store;
    return true;
}

QPixmap CommunityHubPage::avatarFor(int uid, const QString& name, int size) const {
    const QString path = (session_ != nullptr) ? session_->avatarPathFor(uid) : QString();
    return makeAvatarPixmap(path, name, size, uid);
}

QStringList CommunityHubPage::currentUserInterests() const {
    QStringList out;
    if (session_ == nullptr || !session_->isLoggedIn()) return out;
    if (const auto* rec = session_->currentUser()) {
        for (const auto& t : rec->interestTags) {
            const QString s = QString::fromStdString(t).trimmed();
            if (!s.isEmpty() && !out.contains(s)) out.push_back(s);
        }
    }
    if (out.isEmpty()) {
        for (const auto& u : cachedUsers_) {
            if (u.isMe) {
                out = u.interests;
                break;
            }
        }
    }
    return out;
}

QStringList CommunityHubPage::sharedInterestsWith(const travel::net::CommunityUserItem& u) const {
    QStringList shared;
    if (u.isMe || u.interests.isEmpty()) return shared;
    const QStringList mine = currentUserInterests();
    for (const QString& tag : u.interests) {
        if (mine.contains(tag, Qt::CaseInsensitive)) shared.push_back(tag);
    }
    return shared;
}

const travel::net::CommunityUserItem* CommunityHubPage::findCachedUser(int uid) const {
    for (const auto& u : cachedUsers_) {
        if (u.uid == uid) return &u;
    }
    return nullptr;
}

void CommunityHubPage::refreshAll() {
    if (guestHintBar_ != nullptr) {
        guestHintBar_->setVisible(session_ == nullptr || !session_->isLoggedIn());
    }
    travel::net::RemoteStore* store = nullptr;
    if (ensureOnline(&store)) {
        travel::net::SyncVersionInfo ver;
        if (store->fetchSyncVersion(&ver)) {
            lastUsersRev_ = ver.usersRev;
            lastMessagesRev_ = ver.messagesRev;
        }
    }
    refreshServerInfo();
    refreshTravelers(false);
    pendingInboxJump_ = true;
    refreshConversations(false);
    if (liveSyncTimer_ != nullptr && isVisible()) {
        liveSyncTimer_->start();
    }
}

void CommunityHubPage::refreshServerInfo() {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) {
        heroHeader_->setServerStatus(
            false, QStringLiteral("○ 离线模式"),
            QStringLiteral("当前未连接云端或局域网平台服务器，点击「切换节点」即可接入"),
            QStringLiteral("点击右上角「切换节点」接入本机、局域网或云端服务器，开启实时社交"));
        return;
    }

    const QString baseUrl = store->config().baseUrl;
    const QUrl parsed(baseUrl);
    const QString hostShort =
        parsed.host().isEmpty() ? baseUrl : QStringLiteral("%1:%2").arg(parsed.host()).arg(parsed.port(8710));

    QString tooltip = QStringLiteral("当前互通节点：%1\nWeb 社区：%1/community").arg(baseUrl);
    QString subtitle =
        QStringLiteral("探索志同道合的旅行伙伴 · 桌面端与 Web 端实时关注、动态与私信同步");

    if (LocalBackend::isLoopbackUrl(baseUrl)) {
        travel::net::ServerInfo info;
        if (store->fetchServerInfo(&info) && !info.lanUrls.isEmpty()) {
            tooltip = QStringLiteral("本机托管 · 局域网互通：%1\nWeb 社区：%1/community")
                          .arg(info.lanUrls.first());
            subtitle = QStringLiteral("本机托管已开启 · 局域网伙伴可直连 %1/community")
                           .arg(info.lanUrls.first());
        }
    }
    heroHeader_->setServerStatus(true, QStringLiteral("● 在线 · %1").arg(hostShort), tooltip,
                                 subtitle);
}

void CommunityHubPage::refreshTravelers(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureOnline(&store, &err)) {
        cachedUsers_.clear();
        rebuildTravelerGrid();
        if (interactive) {
            motion::showToast(this, err, motion::ToastTone::Warning);
        }
        return;
    }
    QVector<travel::net::CommunityUserItem> list;
    const QString query = searchInput_ ? searchInput_->text().trimmed() : QString();
    if (!store->fetchCommunityUsers(&list, query, &err)) {
        if (interactive) {
            motion::showToast(this, QStringLiteral("加载旅友列表失败：%1").arg(err),
                              motion::ToastTone::Warning);
        }
        return;
    }
    cachedUsers_ = list;
    updateFilterChipCounts();
    updateHeaderStats();
    rebuildTravelerGrid();
    updateChatHeaderFollowState();

    // 首次进入且用户未主动关闭抽屉时，自动精选一位旅友展示在右侧主页抽屉，避免空白
    if (!profileDrawerClosedByUser_ && !cachedUsers_.isEmpty()) {
        bool stillExists = false;
        if (selectedProfileUid_ > 0) {
            for (const auto& u : cachedUsers_) {
                if (u.uid == selectedProfileUid_) {
                    stillExists = true;
                    break;
                }
            }
        }
        if (!stillExists) {
            int pickUid = cachedUsers_.first().uid;
            // 优先挑一位非本人且有兴趣标签或游记/评论的旅友
            for (const auto& u : cachedUsers_) {
                if (!u.isMe && (!u.interests.isEmpty() || u.diaryCount > 0 || u.commentCount > 0)) {
                    pickUid = u.uid;
                    break;
                }
            }
            openProfileInDrawer(pickUid);
        }
    }
}

void CommunityHubPage::updateFilterChipCounts() {
    int total = cachedUsers_.size();
    int following = 0;
    int shared = 0;
    int active = 0;
    for (const auto& u : cachedUsers_) {
        if (u.isFollowing) ++following;
        if (!sharedInterestsWith(u).isEmpty() || (!u.isMe && !u.interests.isEmpty())) ++shared;
        if (u.diaryCount > 0 || u.commentCount > 0) ++active;
    }
    if (filterAllBtn_) filterAllBtn_->setText(QStringLiteral("全部旅友 (%1)").arg(total));
    if (filterFollowingBtn_) filterFollowingBtn_->setText(QStringLiteral("我关注的 (%1)").arg(following));
    if (filterSharedBtn_) filterSharedBtn_->setText(QStringLiteral("同好推荐 (%1)").arg(shared));
    if (filterActiveBtn_) filterActiveBtn_->setText(QStringLiteral("活跃创作者 (%1)").arg(active));
    if (segmentBar_) segmentBar_->setDiscoverCount(total);
}

void CommunityHubPage::updateHeaderStats() {
    int following = 0;
    for (const auto& u : cachedUsers_) {
        if (u.isFollowing) ++following;
    }
    int unread = 0;
    for (const auto& c : cachedConvs_) unread += c.unreadCount;
    if (heroHeader_) {
        heroHeader_->setCommunityStats(cachedUsers_.size(), following, unread);
    }
}

void CommunityHubPage::rebuildTravelerGrid() {
    if (!cardsGrid_) return;
    cardWidgets_.clear();
    clearLayout(cardsGrid_);

    QVector<travel::net::CommunityUserItem> filtered;
    filtered.reserve(cachedUsers_.size());
    for (const auto& u : cachedUsers_) {
        if (activeFilter_ == DiscoverFilter::Following && !u.isFollowing) continue;
        if (activeFilter_ == DiscoverFilter::SharedInterests &&
            sharedInterestsWith(u).isEmpty() && (u.isMe || u.interests.isEmpty())) {
            continue;
        }
        if (activeFilter_ == DiscoverFilter::ActiveCreators &&
            u.diaryCount <= 0 && u.commentCount <= 0) {
            continue;
        }
        filtered.push_back(u);
    }

    // 排序策略
    std::stable_sort(filtered.begin(), filtered.end(),
                     [this](const travel::net::CommunityUserItem& a,
                            const travel::net::CommunityUserItem& b) {
                         if (activeSort_ == DiscoverSort::Followers) {
                             if (a.followerCount != b.followerCount)
                                 return a.followerCount > b.followerCount;
                             return a.diaryCount + a.commentCount > b.diaryCount + b.commentCount;
                         }
                         if (activeSort_ == DiscoverSort::RecentActive) {
                             return a.lastLoginAt > b.lastLoginAt;
                         }
                         // 综合推荐：共同兴趣 > 游记与评论活跃度 > 粉丝数（本人放末尾或置顶均可，放次位不挡探索）
                         auto score = [this](const travel::net::CommunityUserItem& u) {
                             if (u.isMe) return -1;
                             int s = sharedInterestsWith(u).size() * 40;
                             s += u.diaryCount * 15 + u.commentCount * 6 + u.followerCount * 5;
                             s += u.interests.size() * 3;
                             if (u.isFollowing) s += 8;
                             return s;
                         };
                         const int sa = score(a);
                         const int sb = score(b);
                         if (sa != sb) return sa > sb;
                         return a.uid < b.uid;
                     });

    if (filtered.isEmpty()) {
        auto* emptyBox = new QFrame(cardsHost_);
        ThemeManager::instance().setSheet(
            emptyBox, QStringLiteral("QFrame { background:#FFFFFF; border:1px dashed #CBD5E1; "
                                     "border-radius:14px; }"));
        auto* el = new QVBoxLayout(emptyBox);
        el->setContentsMargins(24, 42, 24, 42);
        el->setSpacing(8);
        auto* icon = new QLabel(emptyBox);
        icon->setAlignment(Qt::AlignCenter);
        icon->setPixmap(makeSocialIconPixmap(SocialIconKind::Discover, 42, QColor("#94A3B8")));
        auto* txt = new QLabel(
            cachedUsers_.isEmpty()
                ? QStringLiteral("暂未检索到匹配的旅友，试试清空关键词或切换节点")
                : QStringLiteral("当前筛选条件下暂无旅友，点击「全部旅友」看看大家吧"),
            emptyBox);
        txt->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            txt, QStringLiteral("QLabel { color:#64748B; font-size:13px; font-weight:600; "
                                "background:transparent; border:none; }"));
        el->addWidget(icon);
        el->addWidget(txt);
        cardsGrid_->addWidget(emptyBox, 0, 0, 1, 2);
        return;
    }

    // 抽屉关闭时用 3 列宽画廊，抽屉展开时用舒适 2 列卡片流（用 isHidden 判定，避免窗口首次 show 前 isVisible 为 false 导致误判 3 列挤压）
    const bool drawerClosed = (profilePanel_ != nullptr &&
                               (profilePanel_->isHidden() || profileDrawerClosedByUser_));
    const int cols = drawerClosed ? 3 : 2;
    for (int i = 0; i < 4; ++i) {
        cardsGrid_->setColumnStretch(i, i < cols ? 1 : 0);
    }

    for (int i = 0; i < filtered.size(); ++i) {
        const auto& u = filtered[i];
        auto* card = new TravelerCardWidget(u, avatarFor(u.uid, u.name, 46),
                                            sharedInterestsWith(u),
                                            u.uid == selectedProfileUid_, cardsHost_);
        connect(card, &TravelerCardWidget::cardClicked, this,
                &CommunityHubPage::openProfileInDrawer);
        connect(card, &TravelerCardWidget::followClicked, this,
                &CommunityHubPage::handleToggleFollow);
        connect(card, &TravelerCardWidget::chatClicked, this, [this](int uid) {
            if (const auto* item = findCachedUser(uid)) {
                handleStartChat(item->uid, item->name);
            }
        });
        cardWidgets_.insert(u.uid, card);
        cardsGrid_->addWidget(card, i / cols, i % cols);
    }
}

void CommunityHubPage::openProfileInDrawer(int uid) {
    if (uid <= 0 || profilePanel_ == nullptr) return;

    const bool wasHidden = profilePanel_->isHidden();
    selectedProfileUid_ = uid;
    profileDrawerClosedByUser_ = false;
    profilePanel_->setVisible(true);
    if (wasHidden) {
        rebuildTravelerGrid();
    } else {
        for (auto it = cardWidgets_.begin(); it != cardWidgets_.end(); ++it) {
            it.value()->setSelected(it.key() == uid);
        }
    }

    const auto* cached = findCachedUser(uid);
    const QString fallbackName = cached ? cached->name : QStringLiteral("旅友 #%1").arg(uid);
    profilePanel_->showLoading(fallbackName);

    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) {
        profilePanel_->showPlaceholder();
        return;
    }

    travel::net::CommunityUserProfile profile;
    QString err;
    if (!store->fetchCommunityUserProfile(uid, &profile, &err)) {
        motion::showToast(this, QStringLiteral("加载旅友主页失败：%1").arg(err),
                          motion::ToastTone::Warning);
        profilePanel_->showPlaceholder();
        return;
    }

    const bool isMe = (session_ != nullptr && session_->isLoggedIn() &&
                       session_->currentUid() == profile.uid);
    QStringList shared;
    if (cached) {
        shared = sharedInterestsWith(*cached);
    } else if (!isMe) {
        const QStringList mine = currentUserInterests();
        for (const QString& t : profile.interests) {
            if (mine.contains(t, Qt::CaseInsensitive)) shared.push_back(t);
        }
    }
    profilePanel_->showProfile(profile, avatarFor(profile.uid, profile.name, 56), isMe, shared);
}

void CommunityHubPage::refreshConversations(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) return;

    if (session_ == nullptr || !session_->isLoggedIn()) {
        cachedConvs_.clear();
        syncConversationUi();
        return;
    }

    QVector<travel::net::ConversationItem> list;
    QString err;
    if (!store->fetchConversations(&list, &err)) {
        if (interactive) {
            motion::showToast(this, QStringLiteral("加载私信失败：%1").arg(err),
                              motion::ToastTone::Warning);
        }
        return;
    }
    cachedConvs_ = list;
    const int totalUnread = syncConversationUi();
    updateHeaderStats();

    if (pendingInboxJump_) {
        pendingInboxJump_ = false;
        if (totalUnread > 0 && segmentBar_ != nullptr && segmentBar_->currentIndex() != 1) {
            const QSignalBlocker blocker(segmentBar_);
            segmentBar_->setCurrentIndex(1, false);
            if (mainStack_ != nullptr) mainStack_->setCurrentIndex(1);
        }
    }

    if (activePeerUid_ > 0) {
        loadChatWith(activePeerUid_, activePeerName_, false, false);
    } else if (!cachedConvs_.isEmpty() && mainStack_ != nullptr && mainStack_->currentIndex() == 1) {
        // 停在消息页且尚未选中会话时，自动打开最新一条会话，更贴近微信体验
        loadChatWith(cachedConvs_.first().peerUid, cachedConvs_.first().peerName, false, false);
    }
}

int CommunityHubPage::syncConversationUi() {
    int totalUnread = 0;
    for (const auto& c : cachedConvs_) totalUnread += c.unreadCount;

    if (segmentBar_ != nullptr) {
        segmentBar_->setUnreadCount(totalUnread);
    }
    if (convUnreadBtn_ != nullptr) {
        convUnreadBtn_->setText(totalUnread > 0 ? QStringLiteral("未读 (%1)").arg(totalUnread)
                                                : QStringLiteral("未读"));
    }
    if (convListLayout_ == nullptr) return totalUnread;

    convRowWidgets_.clear();
    clearLayout(convListLayout_);

    if (session_ == nullptr || !session_->isLoggedIn()) {
        auto* card = new QFrame(convScroll_);
        ThemeManager::instance().setSheet(
            card, QStringLiteral("QFrame { background:#F8FAFC; border:1px dashed #CBD5E1; "
                                 "border-radius:12px; }"));
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(16, 24, 16, 24);
        cl->setSpacing(10);
        auto* lbl = new QLabel(QStringLiteral("登录后即可查看站内私信\n并实时接收点赞与回复提醒"), card);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setWordWrap(true);
        ThemeManager::instance().setSheet(
            lbl, QStringLiteral("QLabel { color:#64748B; font-size:12px; "
                                "background:transparent; border:none; }"));
        auto* btn = new QPushButton(QStringLiteral("立即登录"), card);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(30);
        ThemeManager::instance().setSheet(
            btn, QStringLiteral(
                     "QPushButton { background:#2563EB; color:#FFFFFF; border:none; "
                     "border-radius:15px; min-height:28px; max-height:30px; padding:0px 16px; "
                     "font-size:12px; font-weight:700; }"
                     "QPushButton:hover { background:#1D4ED8; }"));
        connect(btn, &QPushButton::clicked, this, &CommunityHubPage::loginRequested);
        cl->addWidget(lbl);
        cl->addWidget(btn, 0, Qt::AlignCenter);
        convListLayout_->addWidget(card);
        return totalUnread;
    }

    const QString kw = convSearchInput_ ? convSearchInput_->text().trimmed() : QString();
    int shown = 0;
    for (const auto& c : cachedConvs_) {
        if (convUnreadOnly_ && c.unreadCount <= 0) continue;
        if (!kw.isEmpty() && !c.peerName.contains(kw, Qt::CaseInsensitive) &&
            !c.lastMessage.contains(kw, Qt::CaseInsensitive)) {
            continue;
        }
        auto* row = new ConversationRowWidget(c, avatarFor(c.peerUid, c.peerName, 44),
                                              c.peerUid == activePeerUid_, convScroll_);
        connect(row, &ConversationRowWidget::clicked, this, [this](int peerUid) {
            for (const auto& item : cachedConvs_) {
                if (item.peerUid == peerUid) {
                    loadChatWith(item.peerUid, item.peerName, false, false);
                    break;
                }
            }
        });
        convRowWidgets_.insert(c.peerUid, row);
        convListLayout_->addWidget(row);
        ++shown;
    }

    if (shown == 0) {
        auto* tip = new QLabel(
            cachedConvs_.isEmpty()
                ? QStringLiteral("还没有私信或互动通知\n去「发现旅友」打个招呼吧")
                : QStringLiteral("没有匹配的会话记录"),
            convScroll_);
        tip->setAlignment(Qt::AlignCenter);
        tip->setWordWrap(true);
        ThemeManager::instance().setSheet(
            tip, QStringLiteral("QLabel { color:#94A3B8; font-size:12px; padding:32px 12px; "
                                "background:transparent; border:none; }"));
        convListLayout_->addWidget(tip);
    }
    return totalUnread;
}

void CommunityHubPage::updateChatHeaderFollowState() {
    if (chatFollowBtn_ == nullptr || activePeerUid_ <= 0) return;
    const auto* u = findCachedUser(activePeerUid_);
    const bool isMe = (session_ != nullptr && session_->currentUid() == activePeerUid_);
    chatFollowBtn_->setVisible(!isMe);
    if (!isMe && u != nullptr) {
        chatFollowBtn_->setState(u->isFollowing ? FollowPillButton::State::Following
                                                : FollowPillButton::State::NotFollowing,
                                 false);
    }
}

void CommunityHubPage::updateSendButtonVisual() {
    if (sendBtn_ == nullptr) return;
    const bool canSend =
        (activePeerUid_ > 0 && msgInput_ != nullptr && !msgInput_->toPlainText().trimmed().isEmpty());
    sendBtn_->setEnabled(canSend);
    sendBtn_->setIcon(QIcon(makeSocialIconPixmap(
        SocialIconKind::Send, 14, canSend ? QColor("#FFFFFF") : QColor("#64748B"))));
}

void CommunityHubPage::loadChatWith(int peerUid, const QString& peerName, bool switchToChat,
                                    bool forceRebuild) {
    if (switchToChat && segmentBar_ != nullptr) {
        segmentBar_->setCurrentIndex(1, true);
    }
    const bool switchedPeer = (peerUid != activePeerUid_);
    activePeerUid_ = peerUid;
    activePeerName_ = peerName;

    if (chatPaneStack_ != nullptr) chatPaneStack_->setCurrentIndex(1);
    if (chatPeerAvatar_ != nullptr) {
        chatPeerAvatar_->setPixmap(avatarFor(peerUid, peerName, 38));
    }
    if (chatPeerName_ != nullptr) chatPeerName_->setFullText(peerName);
    if (chatPeerSub_ != nullptr) {
        QString sub = QStringLiteral("UID #%1 · 实时私信").arg(peerUid);
        if (const auto* u = findCachedUser(peerUid)) {
            if (u->role == QLatin1String("admin")) {
                sub = QStringLiteral("UID #%1 · 社区管理员").arg(peerUid);
            } else if (!u->interests.isEmpty()) {
                sub = QStringLiteral("UID #%1 · 兴趣：%2")
                          .arg(peerUid)
                          .arg(u->interests.mid(0, 3).join(QStringLiteral(" / ")));
            }
        }
        chatPeerSub_->setText(sub);
    }
    updateChatHeaderFollowState();

    for (auto it = convRowWidgets_.begin(); it != convRowWidgets_.end(); ++it) {
        it.value()->setSelected(it.key() == peerUid);
    }

    if (msgInput_ != nullptr) {
        msgInput_->setEnabled(true);
        msgInput_->setPlaceholderText(QStringLiteral("发私信给 %1...").arg(peerName));
    }
    if (emojiBtn_ != nullptr) emojiBtn_->setEnabled(true);
    if (quickReplyBtn_ != nullptr) quickReplyBtn_->setEnabled(true);
    updateSendButtonVisual();

    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store) || session_ == nullptr || !session_->isLoggedIn()) return;

    QVector<travel::net::DirectMessageItem> msgs;
    QString err;
    if (!store->fetchMessages(peerUid, &msgs, &err)) return;

    bool clearedUnread = false;
    for (auto& c : cachedConvs_) {
        if (c.peerUid == peerUid && c.unreadCount != 0) {
            c.unreadCount = 0;
            clearedUnread = true;
        }
    }
    if (clearedUnread) {
        syncConversationUi();
        updateHeaderStats();
    }

    // 计算签名：若与当前已渲染气泡流完全一致则跳过重绘，杜绝心跳闪烁和滚动条跳动
    const int lastId = msgs.isEmpty() ? 0 : msgs.last().id;
    const bool lastRead = msgs.isEmpty() ? false : msgs.last().isRead;
    const QString sig = QStringLiteral("%1|%2|%3|%4")
                            .arg(peerUid)
                            .arg(msgs.size())
                            .arg(lastId)
                            .arg(lastRead ? 1 : 0);
    if (!forceRebuild && !switchedPeer && sig == lastRenderedChatSig_) {
        return;
    }
    lastRenderedChatSig_ = sig;

    // 记录滚动条是否在底部附近：若用户正向上翻看历史记录，不强制拉回底部
    bool shouldAutoScroll = switchedPeer || forceRebuild;
    if (!shouldAutoScroll && chatScroll_ != nullptr && chatScroll_->verticalScrollBar() != nullptr) {
        auto* sb = chatScroll_->verticalScrollBar();
        shouldAutoScroll = (sb->maximum() - sb->value() <= 80);
    }

    rebuildChatStream(msgs);

    if (shouldAutoScroll && chatScroll_ != nullptr) {
        QTimer::singleShot(0, this, [this]() {
            if (chatScroll_ != nullptr && chatScroll_->verticalScrollBar() != nullptr) {
                chatScroll_->verticalScrollBar()->setValue(
                    chatScroll_->verticalScrollBar()->maximum());
            }
        });
    }
}

void CommunityHubPage::rebuildChatStream(const QVector<travel::net::DirectMessageItem>& msgs) {
    if (chatStreamLayout_ == nullptr) return;
    clearLayout(chatStreamLayout_);

    if (msgs.isEmpty()) {
        auto* welcomeCard = new QFrame(chatStreamHost_);
        ThemeManager::instance().setSheet(
            welcomeCard, QStringLiteral("QFrame { background:#FFFFFF; border:1px solid #E2E8F0; "
                                        "border-radius:16px; }"));
        auto* wl = new QVBoxLayout(welcomeCard);
        wl->setContentsMargins(20, 22, 20, 22);
        wl->setSpacing(10);

        auto* av = new QLabel(welcomeCard);
        av->setAlignment(Qt::AlignCenter);
        av->setPixmap(avatarFor(activePeerUid_, activePeerName_, 52));
        auto* title = new QLabel(QStringLiteral("开始与 %1 聊天").arg(activePeerName_), welcomeCard);
        title->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            title, QStringLiteral("QLabel { color:#0F172A; font-size:15px; font-weight:800; "
                                  "background:transparent; border:none; }"));
        auto* desc = new QLabel(QStringLiteral("点选下方一句破冰问候，马上开启交流吧"), welcomeCard);
        desc->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            desc, QStringLiteral("QLabel { color:#64748B; font-size:12px; "
                                 "background:transparent; border:none; }"));

        wl->addWidget(av);
        wl->addWidget(title);
        wl->addWidget(desc);

        for (int i = 0; i < 3 && i < quickIcebreakers().size(); ++i) {
            const QString phrase = quickIcebreakers()[i];
            auto* chip = new QPushButton(phrase, welcomeCard);
            chip->setCursor(Qt::PointingHandCursor);
            ThemeManager::instance().setSheet(
                chip, QStringLiteral(
                          "QPushButton { background:#EFF6FF; color:#1D4ED8; "
                          "border:1px solid #BFDBFE; border-radius:14px; "
                          "padding:7px 14px; font-size:12px; font-weight:600; text-align:left; }"
                          "QPushButton:hover { background:#DBEAFE; border-color:#60A5FA; }"));
            connect(chip, &QPushButton::clicked, this, [this, phrase]() { sendTextMessage(phrase); });
            wl->addWidget(chip);
        }

        auto* centerRow = new QHBoxLayout();
        centerRow->addStretch(1);
        centerRow->addWidget(welcomeCard);
        centerRow->addStretch(1);
        chatStreamLayout_->addSpacing(28);
        chatStreamLayout_->addLayout(centerRow);
        chatStreamLayout_->addStretch(1);
        return;
    }

    const int myUid = (session_ != nullptr) ? session_->currentUid() : 0;
    const QString myName = (session_ != nullptr && session_->currentUser() != nullptr)
                               ? QString::fromStdString(session_->currentUser()->name)
                               : QStringLiteral("我");
    const QPixmap myAv = avatarFor(myUid, myName, 34);
    const QPixmap peerAv = avatarFor(activePeerUid_, activePeerName_, 34);

    // 找出最后一条自己发送的消息索引，用来显示「已读 / 已送达」状态
    int lastMineIdx = -1;
    for (int i = msgs.size() - 1; i >= 0; --i) {
        if (msgs[i].isMine) {
            lastMineIdx = i;
            break;
        }
    }

    qint64 prevDividerTs = 0;
    int prevSenderUid = -1;
    for (int i = 0; i < msgs.size(); ++i) {
        const auto& m = msgs[i];
        if (m.createdAt > 0 && (prevDividerTs == 0 || (m.createdAt - prevDividerTs) >= 300)) {
            chatStreamLayout_->addWidget(new ChatTimeDivider(m.createdAt, chatStreamHost_));
            prevDividerTs = m.createdAt;
            prevSenderUid = -1;
        }
        const bool showSenderName = (!m.isMine && m.senderUid != prevSenderUid);
        const bool showReceipt = (i == lastMineIdx);
        auto* bubble = new ChatBubbleWidget(m, m.isMine ? myAv : peerAv, showSenderName,
                                            showReceipt, chatStreamHost_);
        connect(bubble, &ChatBubbleWidget::avatarClicked, this, [this](int uid) {
            if (uid <= 0) return;
            profileDrawerClosedByUser_ = false;
            if (segmentBar_ != nullptr) segmentBar_->setCurrentIndex(0, true);
            openProfileInDrawer(uid);
        });
        chatStreamLayout_->addWidget(bubble);
        prevSenderUid = m.senderUid;
    }
    chatStreamLayout_->addStretch(1);
}

void CommunityHubPage::handleToggleFollow(int targetUid) {
    if (session_ == nullptr || !session_->isLoggedIn()) {
        motion::showToast(this, QStringLiteral("请先登录账号后再关注旅友"),
                          motion::ToastTone::Info);
        emit loginRequested();
        return;
    }
    if (targetUid == session_->currentUid()) {
        motion::showToast(this, QStringLiteral("不能关注自己哦"), motion::ToastTone::Info);
        return;
    }

    bool currentlyFollowing = false;
    QString targetName;
    for (const auto& u : cachedUsers_) {
        if (u.uid == targetUid) {
            currentlyFollowing = u.isFollowing;
            targetName = u.name;
            break;
        }
    }

    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureOnline(&store, &err)) {
        motion::showToast(this, err, motion::ToastTone::Warning);
        return;
    }

    int newFollowerCount = -1;
    const bool wantFollow = !currentlyFollowing;
    if (!store->setFollowUser(targetUid, wantFollow, &newFollowerCount, &err)) {
        motion::showToast(this, QStringLiteral("操作失败：%1").arg(err),
                          motion::ToastTone::Warning);
        return;
    }

    // 立即乐观同步本地缓存、卡片按钮、右侧抽屉与聊天顶栏，提供零延迟交互爽感
    for (auto& u : cachedUsers_) {
        if (u.uid == targetUid) {
            u.isFollowing = wantFollow;
            if (newFollowerCount >= 0) {
                u.followerCount = newFollowerCount;
            } else {
                u.followerCount = std::max(0, u.followerCount + (wantFollow ? 1 : -1));
            }
            newFollowerCount = u.followerCount;
            break;
        }
    }
    if (auto* card = cardWidgets_.value(targetUid, nullptr)) {
        card->setFollowing(wantFollow, newFollowerCount, true);
    }
    if (profilePanel_ != nullptr && profilePanel_->currentUid() == targetUid) {
        profilePanel_->updateFollowState(wantFollow, newFollowerCount);
    }
    updateChatHeaderFollowState();
    updateFilterChipCounts();
    updateHeaderStats();

    motion::showToast(this,
                      wantFollow
                          ? QStringLiteral("已关注 %1").arg(targetName.isEmpty() ? QStringLiteral("该旅友") : targetName)
                          : QStringLiteral("已取消关注 %1").arg(targetName.isEmpty() ? QStringLiteral("该旅友") : targetName),
                      wantFollow ? motion::ToastTone::Success : motion::ToastTone::Info);
}

void CommunityHubPage::handleStartChat(int targetUid, const QString& targetName) {
    if (session_ == nullptr || !session_->isLoggedIn()) {
        motion::showToast(this, QStringLiteral("请先登录账号后再发送私信"),
                          motion::ToastTone::Info);
        emit loginRequested();
        return;
    }
    if (targetUid == session_->currentUid()) {
        motion::showToast(this, QStringLiteral("不能给自己发私信哦"), motion::ToastTone::Info);
        return;
    }
    loadChatWith(targetUid, targetName, true, true);
    if (msgInput_ != nullptr) msgInput_->setFocus();
}

void CommunityHubPage::onSendMessage() {
    if (msgInput_ == nullptr) return;
    const QString text = msgInput_->toPlainText().trimmed();
    if (text.isEmpty()) return;
    sendTextMessage(text);
}

void CommunityHubPage::sendTextMessage(const QString& text) {
    if (activePeerUid_ <= 0 || text.trimmed().isEmpty()) return;
    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureOnline(&store, &err)) {
        motion::showToast(this, err, motion::ToastTone::Warning);
        return;
    }

    bool filtered = false;
    if (!store->sendDirectMessage(activePeerUid_, text.trimmed(), nullptr, &filtered, &err)) {
        QMessageBox::warning(this, QStringLiteral("私信发送被拒绝"), err);
        return;
    }
    if (msgInput_ != nullptr) {
        msgInput_->clear();
        msgInput_->setFocus();
    }
    loadChatWith(activePeerUid_, activePeerName_, false, true);
    refreshConversations(false);
    if (filtered) {
        motion::showToast(this, QStringLiteral("私信已发送，敏感词已自动替换为 ***"),
                          motion::ToastTone::Warning);
    }
}

void CommunityHubPage::onSwitchServer() {
    if (session_ == nullptr) return;
    const QString currentUrl =
        (session_->remoteStore() != nullptr) ? session_->remoteStore()->config().baseUrl
                                             : QStringLiteral("http://127.0.0.1:8710");
    bool ok = false;
    const QString target = QInputDialog::getText(
                               this, QStringLiteral("切换平台互通节点"),
                               QStringLiteral("输入平台后端地址（本机 http://127.0.0.1:8710，或局域网/云端 http://<IP>:8710）："),
                               QLineEdit::Normal, currentUrl, &ok)
                               .trimmed();
    if (!ok || target.isEmpty()) return;

    QString err;
    if (!session_->connectToServer(target, &err)) {
        QMessageBox::warning(this, QStringLiteral("连接失败"), err);
        return;
    }
    refreshAll();
    motion::showToast(this, QStringLiteral("已切换并接入节点：%1").arg(target),
                      motion::ToastTone::Success);
}

void CommunityHubPage::onOpenWebCommunity() {
    QString baseUrl;
    if (session_ != nullptr && session_->isRemoteBacked() && session_->remoteStore() != nullptr) {
        baseUrl = session_->remoteStore()->config().baseUrl;
    } else {
        QString err;
        if (!LocalBackend::ensureRunning(&baseUrl, &err)) {
            QMessageBox::warning(this, QStringLiteral("无法启动本地后端"), err);
            return;
        }
        if (session_ != nullptr) session_->connectLocalBackend();
    }
    while (baseUrl.endsWith(QLatin1Char('/'))) baseUrl.chop(1);
    QDesktopServices::openUrl(QUrl(baseUrl + QStringLiteral("/community")));
}

void CommunityHubPage::pollLiveSync() {
    if (syncProbeInFlight_ || syncNam_ == nullptr || !isVisible()) return;
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) return;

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
        const qint64 mRev =
            static_cast<qint64>(obj.value(QStringLiteral("messagesRev")).toDouble());
        if (uRev <= 0 && mRev <= 0) return;

        if (lastUsersRev_ == 0 && lastMessagesRev_ == 0) {
            lastUsersRev_ = uRev;
            lastMessagesRev_ = mRev;
            return;
        }
        const bool uChanged = (uRev != lastUsersRev_);
        const bool mChanged = (mRev != lastMessagesRev_);
        lastUsersRev_ = uRev;
        lastMessagesRev_ = mRev;
        if (uChanged) refreshTravelers(false);
        if (mChanged) refreshConversations(false);
    });
}

}  // namespace travel::ui
