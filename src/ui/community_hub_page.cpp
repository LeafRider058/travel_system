// src/ui/community_hub_page.cpp
#include "community_hub_page.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <memory>

#include "app_theme.h"
#include "emoji_picker.h"
#include "local_backend.h"
#include "theme.h"
#include "user_session.h"

namespace travel::ui {

namespace {

QTableWidgetItem* makeCell(const QString& text, const QColor& fg = QColor(), bool bold = false) {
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

QString fmtEpoch(qint64 ts) {
    if (ts <= 0) return QStringLiteral("—");
    return QDateTime::fromSecsSinceEpoch(ts).toString(QStringLiteral("MM-dd HH:mm"));
}

// 私信页签的两个固定标题：有未读时换成带数字的那个。
// 「点赞/回复通知」也是私信消息，所以未读数把它们一并算进去，
// 用户不用打开私信页就能看到「有 3 条未读」。
const char* const kMessagesTabTitle = "💬 旅友站内私信（实时同步）";
// 服务的通知正文统一带 🔔 前缀（server.py::Store::NOTIFY_TAG），这里据此区分
// 「互动通知」与「真人对话」，列表图标和标题都能看出来。
const char* const kNoticeTag = "🔔";

}  // namespace

CommunityHubPage::CommunityHubPage(UserSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("CommunityHubRoot"));
    setStyleSheet(QStringLiteral("QWidget#CommunityHubRoot { background-color:%1; }")
                      .arg(QString::fromUtf8(bg::kCanvas)));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 16);
    root->setSpacing(12);

    root->addWidget(createHeaderCard());

    tabs_ = new QTabWidget(this);
    tabs_->setDocumentMode(true);
    tabs_->setStyleSheet(QStringLiteral(
        "QTabWidget::pane { border:1px solid #E2E8F0; border-radius:12px; background:#FFFFFF; "
        "margin-top:-1px; }"
        "QTabBar::tab { background:#F1F5F9; color:#475569; padding:9px 18px; margin-right:6px; "
        "border-top-left-radius:10px; border-top-right-radius:10px; font-weight:700; font-size:13px; }"
        "QTabBar::tab:selected { background:#FFFFFF; color:#1D4ED8; border:1px solid #E2E8F0; "
        "border-bottom:2px solid #2563EB; }"));
    tabs_->addTab(createTravelersTab(), QStringLiteral("👥 旅友名录与关注互通"));
    tabs_->addTab(createMessagesTab(), QString::fromUtf8(kMessagesTabTitle));
    root->addWidget(tabs_, 1);

    // 切到私信页就拉一次：点赞/回复产生的互动通知靠这一步立刻可见，
    // 不必等 2.5s 心跳，也不要求用户先点「刷新」。
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
        if (index == 1) refreshConversations(false);
    });

    if (session_ != nullptr) {
        connect(session_, &UserSession::currentUserChanged, this, [this](int) {
            if (isVisible()) refreshAll();
        });
        connect(session_, &UserSession::remoteBackendChanged, this,
                [this](bool, const QString&) {
                    if (isVisible()) refreshAll();
                });
    }

    syncNam_ = new QNetworkAccessManager(this);
    liveSyncTimer_ = new QTimer(this);
    liveSyncTimer_->setInterval(2500);
    connect(liveSyncTimer_, &QTimer::timeout, this, &CommunityHubPage::pollLiveSync);
    liveSyncTimer_->start();
}

QWidget* CommunityHubPage::createHeaderCard() {
    auto* hero = new GradientPanel(GradientPanel::Surface::Hero, this);
    hero->setObjectName(QStringLiteral("CommunityHeaderCard"));
    applyCardShadow(hero, 22, 6, 28);

    auto* row = new QHBoxLayout(hero);
    row->setContentsMargins(22, 16, 22, 16);
    row->setSpacing(12);

    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(4);

    auto* titleRow = new QHBoxLayout();
    titleRow->setSpacing(10);
    auto* title = new QLabel(QStringLiteral("🌐 旅友广场 · 多端真实用户互通平台"), hero);
    title->setStyleSheet(QStringLiteral("color:#FFFFFF; font-size:19px; font-weight:800;"
                                        "background:transparent; border:none;"));
    serverPill_ = new QLabel(QStringLiteral("● 检测连接中..."), hero);
    serverPill_->setStyleSheet(QStringLiteral(
        "background:rgba(16,185,129,0.22); color:#6EE7B7; border:1px solid rgba(110,231,183,0.4);"
        "border-radius:999px; padding:2px 10px; font-size:11.5px; font-weight:700;"));
    titleRow->addWidget(title);
    titleRow->addWidget(serverPill_);
    titleRow->addStretch(1);

    lanShareLabel_ = new QLabel(
        QStringLiteral("全部桌面端与 Web 端注册用户实时互通：查看主页、互相关注、站内私信与实时评论同步"),
        hero);
    lanShareLabel_->setWordWrap(true);
    lanShareLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lanShareLabel_->setStyleSheet(QStringLiteral("color:rgba(226,238,252,0.88); font-size:12px;"
                                                 "background:transparent; border:none;"));
    leftCol->addLayout(titleRow);
    leftCol->addWidget(lanShareLabel_);
    row->addLayout(leftCol, 1);

    auto makeGlass = [hero](const QString& text) {
        auto* b = new QPushButton(text, hero);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background:rgba(255,255,255,0.14); color:#FFFFFF;"
            "border:1px solid rgba(255,255,255,0.28); border-radius:9px;"
            "padding:8px 13px; font-size:12.5px; font-weight:700; }"
            "QPushButton:hover { background:rgba(255,255,255,0.24); }"));
        return b;
    };

    auto* switchBtn = makeGlass(QStringLiteral("⚙ 切换服务器"));
    connect(switchBtn, &QPushButton::clicked, this, &CommunityHubPage::onSwitchServer);

    auto* webBtn = makeGlass(QStringLiteral("🌐 打开 Web 社区"));
    connect(webBtn, &QPushButton::clicked, this, &CommunityHubPage::onOpenWebCommunity);

    auto* refreshBtn = new QPushButton(QStringLiteral("↻ 刷新"), hero);
    refreshBtn->setCursor(Qt::PointingHandCursor);
    refreshBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#FFFFFF; color:#1E3A8A; border:none; border-radius:9px;"
        "padding:8px 15px; font-size:12.5px; font-weight:800; }"
        "QPushButton:hover { background:#EBF3FF; }"));
    connect(refreshBtn, &QPushButton::clicked, this, &CommunityHubPage::refreshAll);

    row->addWidget(switchBtn);
    row->addWidget(webBtn);
    row->addWidget(refreshBtn);
    return hero;
}

QWidget* CommunityHubPage::createTravelersTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    auto* searchRow = new QHBoxLayout();
    searchRow->setSpacing(8);
    searchInput_ = new QLineEdit(page);
    searchInput_->setPlaceholderText(QStringLiteral("🔍 搜索平台旅友用户名或兴趣标签（如：摄影 / 湖泊 / xiaoyu）..."));
    searchInput_->setClearButtonEnabled(true);
    searchInput_->setMinimumHeight(34);
    connect(searchInput_, &QLineEdit::returnPressed, this, [this]() { refreshTravelers(true); });

    auto* searchBtn = new QPushButton(QStringLiteral("搜索旅友"), page);
    searchBtn->setMinimumHeight(34);
    searchBtn->setCursor(Qt::PointingHandCursor);
    connect(searchBtn, &QPushButton::clicked, this, [this]() { refreshTravelers(true); });

    searchRow->addWidget(searchInput_, 1);
    searchRow->addWidget(searchBtn);
    layout->addLayout(searchRow);

    usersTable_ = new QTableWidget(0, 7, page);
    usersTable_->setHorizontalHeaderLabels({
        QStringLiteral("UID"), QStringLiteral("旅友用户名"), QStringLiteral("身份 / 状态"),
        QStringLiteral("兴趣标签"), QStringLiteral("粉丝 / 关注"),
        QStringLiteral("游记 / 评论 / 收藏"), QStringLiteral("互动关系")
    });
    usersTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    usersTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    usersTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    usersTable_->setAlternatingRowColors(true);
    usersTable_->verticalHeader()->setVisible(false);
    usersTable_->verticalHeader()->setDefaultSectionSize(36);
    usersTable_->setShowGrid(false);
    usersTable_->setStyleSheet(QStringLiteral(
        "QTableWidget { background:#FFFFFF; border:1px solid #E2E8F0; border-radius:10px; "
        "font-size:12.5px; color:#1E293B; }"
        "QTableWidget::item { padding:4px 8px; border-bottom:1px solid #F1F5F9; }"
        "QTableWidget::item:selected { background:#EBF3FF; color:#1E3A8A; }"
        "QHeaderView::section { background:#F8FAFC; color:#475569; font-weight:700; "
        "font-size:12px; border:none; border-bottom:1px solid #E2E8F0; padding:7px 8px; }"));
    usersTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    usersTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    usersTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::ResizeToContents);
    connect(usersTable_, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) { onInspectProfile(); });
    layout->addWidget(usersTable_, 1);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);
    auto* profileBtn = new QPushButton(QStringLiteral("🔍 查看旅友公开主页"), page);
    profileBtn->setCursor(Qt::PointingHandCursor);
    connect(profileBtn, &QPushButton::clicked, this, &CommunityHubPage::onInspectProfile);

    auto* followBtn = new QPushButton(QStringLiteral("❤ 关注 / 取消关注"), page);
    followBtn->setProperty("role", "accent");
    followBtn->setCursor(Qt::PointingHandCursor);
    connect(followBtn, &QPushButton::clicked, this, &CommunityHubPage::onToggleFollow);

    auto* chatBtn = new QPushButton(QStringLiteral("💬 发送站内私信"), page);
    chatBtn->setProperty("role", "purple");
    chatBtn->setCursor(Qt::PointingHandCursor);
    connect(chatBtn, &QPushButton::clicked, this, &CommunityHubPage::onStartChat);

    actRow->addWidget(profileBtn);
    actRow->addWidget(followBtn);
    actRow->addWidget(chatBtn);
    actRow->addStretch(1);
    layout->addLayout(actRow);
    return page;
}

QWidget* CommunityHubPage::createMessagesTab() {
    auto* page = new QWidget(this);
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(14, 14, 14, 14);
    layout->setSpacing(10);

    auto* splitter = new QSplitter(Qt::Horizontal, page);
    splitter->setChildrenCollapsible(false);

    // 左侧会话列表
    auto* leftBox = new QWidget(splitter);
    auto* leftVBox = new QVBoxLayout(leftBox);
    leftVBox->setContentsMargins(0, 0, 6, 0);
    leftVBox->setSpacing(8);

    auto* leftHead = new QHBoxLayout();
    auto* leftTitle = new QLabel(QStringLiteral("💬 最近私信会话"), leftBox);
    leftTitle->setStyleSheet(QStringLiteral("font-weight:800; font-size:13.5px; color:#0F172A;"));
    auto* refBtn = new QPushButton(QStringLiteral("刷新"), leftBox);
    refBtn->setProperty("role", "secondary");
    refBtn->setFixedHeight(28);
    connect(refBtn, &QPushButton::clicked, this, [this]() { refreshConversations(true); });
    leftHead->addWidget(leftTitle);
    leftHead->addStretch(1);
    leftHead->addWidget(refBtn);
    leftVBox->addLayout(leftHead);

    convList_ = new QListWidget(leftBox);
    convList_->setStyleSheet(QStringLiteral(
        "QListWidget { background:#FFFFFF; border:1px solid #E2E8F0; border-radius:10px; padding:4px; }"
        "QListWidget::item { padding:10px; border-radius:8px; margin-bottom:3px; }"
        "QListWidget::item:selected { background:#EBF3FF; color:#1E3A8A; font-weight:700; }"));
    connect(convList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < cachedConvs_.size()) {
            loadChatWith(cachedConvs_[row].peerUid, cachedConvs_[row].peerName, false);
        }
    });
    leftVBox->addWidget(convList_, 1);

    // 右侧聊天窗口
    auto* rightBox = new QWidget(splitter);
    auto* rightVBox = new QVBoxLayout(rightBox);
    rightVBox->setContentsMargins(6, 0, 0, 0);
    rightVBox->setSpacing(8);

    chatHeaderLabel_ = new QLabel(QStringLiteral("请从左侧选择会话，或在「旅友名录」点击「发送站内私信」"), rightBox);
    chatHeaderLabel_->setStyleSheet(QStringLiteral(
        "background:#F8FAFC; border:1px solid #E2E8F0; border-radius:9px; "
        "padding:9px 14px; font-weight:700; font-size:13.5px; color:#0F172A;"));
    rightVBox->addWidget(chatHeaderLabel_);

    chatBrowser_ = new QTextBrowser(rightBox);
    chatBrowser_->setOpenExternalLinks(false);
    chatBrowser_->setStyleSheet(QStringLiteral(
        "QTextBrowser { background:#F8FAFC; border:1px solid #E2E8F0; border-radius:10px; padding:10px; }"));
    rightVBox->addWidget(chatBrowser_, 1);

    auto* sendRow = new QHBoxLayout();
    sendRow->setSpacing(8);
    msgInput_ = new QLineEdit(rightBox);
    msgInput_->setPlaceholderText(QStringLiteral("输入私信内容（支持表情，与桌面端/Web端旅友实时互通）..."));
    msgInput_->setMinimumHeight(36);
    msgInput_->setEnabled(false);
    connect(msgInput_, &QLineEdit::returnPressed, this, &CommunityHubPage::onSendMessage);

    emojiBtn_ = createEmojiPickerButton(msgInput_, rightBox, 36);
    emojiBtn_->setEnabled(false);

    sendBtn_ = new QPushButton(QStringLiteral("发送私信"), rightBox);
    sendBtn_->setMinimumHeight(36);
    sendBtn_->setCursor(Qt::PointingHandCursor);
    sendBtn_->setEnabled(false);
    connect(sendBtn_, &QPushButton::clicked, this, &CommunityHubPage::onSendMessage);
    sendRow->addWidget(emojiBtn_);
    sendRow->addWidget(msgInput_, 1);
    sendRow->addWidget(sendBtn_);
    rightVBox->addLayout(sendRow);

    splitter->addWidget(leftBox);
    splitter->addWidget(rightBox);
    splitter->setSizes({290, 740});
    layout->addWidget(splitter);
    return page;
}

bool CommunityHubPage::ensureOnline(travel::net::RemoteStore** outStore, QString* outErr) const {
    if (session_ == nullptr || !session_->isRemoteBacked() || session_->remoteStore() == nullptr) {
        if (outErr != nullptr) *outErr = QStringLiteral("尚未连接平台服务器，请点击右上角「切换服务器」连接");
        return false;
    }
    auto* store = session_->remoteStore();
    if (session_->isLoggedIn()) store->setSessionUid(session_->currentUid());
    if (outStore != nullptr) *outStore = store;
    return true;
}

void CommunityHubPage::refreshAll() {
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
    // 每次「切进旅友广场」都重新判定一次：有未读互动通知就直接落在私信页
    pendingInboxJump_ = true;
    refreshConversations(false);
}

void CommunityHubPage::refreshServerInfo() {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) {
        serverPill_->setText(QStringLiteral("○ 离线状态"));
        lanShareLabel_->setText(QStringLiteral("点击右侧「⚙ 切换服务器」可连接本机、局域网主机或云服务器，实现多端用户互通"));
        return;
    }
    const QString baseUrl = store->config().baseUrl;
    serverPill_->setText(QStringLiteral("● 在线互通 · %1").arg(baseUrl));
    if (LocalBackend::isLoopbackUrl(baseUrl)) {
        travel::net::ServerInfo info;
        if (store->fetchServerInfo(&info) && !info.lanUrls.isEmpty()) {
            lanShareLabel_->setText(
                QStringLiteral("本机托管 · 局域网互通地址：%1 · Web 社区：%1/community")
                    .arg(info.lanUrls.first()));
            return;
        }
    }
    lanShareLabel_->setText(
        QStringLiteral("云端共享平台：%1 · Web 社区：%1/community（所有端注册、评论与私信实时同步）")
            .arg(baseUrl));
}

void CommunityHubPage::refreshTravelers(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    QString err;
    if (!ensureOnline(&store, &err)) {
        if (interactive) QMessageBox::information(this, QStringLiteral("未连接平台"), err);
        return;
    }
    QVector<travel::net::CommunityUserItem> list;
    if (!store->fetchCommunityUsers(&list, searchInput_->text(), &err)) {
        if (interactive) QMessageBox::warning(this, QStringLiteral("加载失败"), err);
        return;
    }
    cachedUsers_ = list;
    usersTable_->setRowCount(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const auto& u = list[i];
        usersTable_->setItem(i, 0, makeCell(QStringLiteral("#%1").arg(u.uid)));
        usersTable_->setItem(i, 1, makeCell(u.name + (u.isMe ? QStringLiteral("（我）") : QString()),
                                            QColor(QStringLiteral("#0F172A")), true));

        QString roleText = (u.role == QLatin1String("admin")) ? QStringLiteral("👑 管理员")
                                                              : QStringLiteral("旅友");
        QColor roleColor = (u.role == QLatin1String("admin")) ? QColor(QStringLiteral("#7C3AED"))
                                                              : QColor(QStringLiteral("#475569"));
        if (u.status == QLatin1String("muted")) {
            roleText += QStringLiteral(" · 禁言中");
            roleColor = QColor(QStringLiteral("#D97706"));
        }
        usersTable_->setItem(i, 2, makeCell(roleText, roleColor, u.role == QLatin1String("admin")));
        usersTable_->setItem(i, 3, makeCell(u.interests.isEmpty() ? QStringLiteral("—")
                                                                  : u.interests.join(QStringLiteral("、"))));
        usersTable_->setItem(i, 4, makeCell(QStringLiteral("粉丝 %1 · 关注 %2")
                                                .arg(u.followerCount)
                                                .arg(u.followingCount)));
        usersTable_->setItem(i, 5, makeCell(QStringLiteral("📝 %1 · 💬 %2 · ❤ %3")
                                                .arg(u.diaryCount)
                                                .arg(u.commentCount)
                                                .arg(u.favoriteCount)));
        const QString rel = u.isMe ? QStringLiteral("本人")
                                   : (u.isFollowing ? QStringLiteral("✓ 已关注") : QStringLiteral("未关注"));
        usersTable_->setItem(i, 6, makeCell(rel,
                                            u.isFollowing ? QColor(QStringLiteral("#059669"))
                                                          : QColor(QStringLiteral("#64748B")),
                                            u.isFollowing));
    }
}

void CommunityHubPage::refreshConversations(bool interactive) {
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) return;
    if (session_ == nullptr || !session_->isLoggedIn()) {
        cachedConvs_.clear();
        convList_->clear();
        convList_->addItem(QStringLiteral("请先登录账号以查看和发送站内私信"));
        syncConversationUi();
        return;
    }
    QVector<travel::net::ConversationItem> list;
    QString err;
    if (!store->fetchConversations(&list, &err)) {
        if (interactive) QMessageBox::warning(this, QStringLiteral("加载私信失败"), err);
        return;
    }
    cachedConvs_ = list;
    const int totalUnread = syncConversationUi();
    // 刚切进本页且有未读（多半是点赞/回复通知）：直接停在私信页，省一次点击。
    // 用 QSignalBlocker 挡住 currentChanged，避免切页签反过来再拉一次会话。
    if (pendingInboxJump_) {
        pendingInboxJump_ = false;
        if (totalUnread > 0 && tabs_ != nullptr && tabs_->currentIndex() != 1) {
            const QSignalBlocker blocker(tabs_);
            tabs_->setCurrentIndex(1);
        }
    }
    if (activePeerUid_ > 0) {
        loadChatWith(activePeerUid_, activePeerName_, false);
    }
}

int CommunityHubPage::syncConversationUi() {
    int totalUnread = 0;
    for (const auto& c : cachedConvs_) totalUnread += c.unreadCount;
    if (tabs_ != nullptr) {
        // 互动通知也是私信消息，未读数一并统计：不用打开私信页就知道「有人赞/回复了我」
        tabs_->setTabText(1, totalUnread > 0
                                 ? QStringLiteral("💬 旅友站内私信（%1 条未读）").arg(totalUnread)
                                 : QString::fromUtf8(kMessagesTabTitle));
    }
    if (convList_ == nullptr) return totalUnread;

    const QSignalBlocker blocker(convList_);
    convList_->clear();
    if (cachedConvs_.isEmpty()) {
        convList_->addItem(QStringLiteral("还没有私信或互动通知\n去「旅友名录」找个旅友聊聊吧"));
        return totalUnread;
    }
    int selectRow = -1;
    for (int i = 0; i < cachedConvs_.size(); ++i) {
        const auto& c = cachedConvs_[i];
        const QString badge =
            c.unreadCount > 0 ? QStringLiteral(" [未读 %1]").arg(c.unreadCount) : QString();
        // 通知会话（有人赞/回复了你的点评）用 🔔 打头，与真人对话区分开
        const bool notice = c.lastMessage.startsWith(QString::fromUtf8(kNoticeTag));
        convList_->addItem(QStringLiteral("%1 %2%3\n%4 · %5")
                               .arg(notice ? QString::fromUtf8(kNoticeTag) : QStringLiteral("💬"),
                                    c.peerName, badge, c.lastMessage.left(28), fmtEpoch(c.lastTime)));
        if (c.peerUid == activePeerUid_) selectRow = i;
    }
    if (selectRow >= 0) convList_->setCurrentRow(selectRow);
    return totalUnread;
}

void CommunityHubPage::loadChatWith(int peerUid, const QString& peerName, bool switchToChat) {
    if (switchToChat && tabs_ != nullptr) tabs_->setCurrentIndex(1);
    activePeerUid_ = peerUid;
    activePeerName_ = peerName;
    chatHeaderLabel_->setText(QStringLiteral("💬 正在与 %1（UID #%2）实时私信交流")
                                  .arg(peerName)
                                  .arg(peerUid));
    msgInput_->setEnabled(true);
    if (emojiBtn_ != nullptr) emojiBtn_->setEnabled(true);
    sendBtn_->setEnabled(true);

    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store) || session_ == nullptr || !session_->isLoggedIn()) return;
    QVector<travel::net::DirectMessageItem> msgs;
    QString err;
    if (!store->fetchMessages(peerUid, &msgs, &err)) return;

    // 打开会话即已读（服务端在 list_messages 里把对方发来的未读标记掉）：
    // 这里同步清掉本地缓存与页签角标，不然刚看完还挂着「未读 3」很别扭。
    bool clearedUnread = false;
    for (auto& c : cachedConvs_) {
        if (c.peerUid == peerUid && c.unreadCount != 0) {
            c.unreadCount = 0;
            clearedUnread = true;
        }
    }
    if (clearedUnread) syncConversationUi();

    QString html = QStringLiteral("<div style='font-family:Microsoft YaHei UI;padding:4px;'>");
    if (msgs.isEmpty()) {
        html += QStringLiteral("<p style='text-align:center;color:#94a3b8;margin-top:40px;'>"
                               "还没有聊天记录，发一条消息打个招呼吧！</p>");
    } else {
        for (const auto& m : msgs) {
            if (m.isMine) {
                html += QStringLiteral(
                    "<table width='100%' cellspacing='0' cellpadding='4'><tr>"
                    "<td width='28%'></td>"
                    "<td align='right'>"
                    "<div style='background:#2563eb;color:#ffffff;padding:8px 12px;border-radius:10px;display:inline-block;text-align:left;'>%1</div><br/>"
                    "<span style='font-size:10.5px;color:#94a3b8;'>我 · %2</span>"
                    "</td></tr></table>")
                            .arg(m.content.toHtmlEscaped(), fmtEpoch(m.createdAt));
            } else {
                // 互动通知（👍/回复 触发）用淡琥珀底 + 琥珀描边，
                // 和真人聊天白底泡泡区分开，但仍排在同一个会话流里可追溯。
                const bool notice = m.content.startsWith(QString::fromUtf8(kNoticeTag));
                html += QStringLiteral(
                    "<table width='100%' cellspacing='0' cellpadding='4'><tr>"
                    "<td align='left'>"
                    "<div style='background:%1;color:#0f172a;border:1px solid %2;padding:8px 12px;border-radius:10px;display:inline-block;'>%3</div><br/>"
                    "<span style='font-size:10.5px;color:#64748b;'>%4 · %5</span>"
                    "</td><td width='28%'></td></tr></table>")
                            .arg(QString::fromLatin1(notice ? "#fffbeb" : "#ffffff"),
                                 QString::fromLatin1(notice ? "#fcd34d" : "#cbd5e1"),
                                 m.content.toHtmlEscaped(), m.senderName.toHtmlEscaped(),
                                 fmtEpoch(m.createdAt));
            }
        }
    }
    html += QStringLiteral("</div>");
    chatBrowser_->setHtml(ThemeManager::rewriteColors(html, ThemeManager::instance().isDark()));
    if (chatBrowser_->verticalScrollBar() != nullptr) {
        chatBrowser_->verticalScrollBar()->setValue(chatBrowser_->verticalScrollBar()->maximum());
    }
}

void CommunityHubPage::onInspectProfile() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一位旅友。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) return;
    travel::net::CommunityUserProfile p;
    QString err;
    if (!store->fetchCommunityUserProfile(cachedUsers_[row].uid, &p, &err)) {
        QMessageBox::warning(this, QStringLiteral("读取失败"), err);
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("旅友公开主页 · %1（UID #%2）").arg(p.name).arg(p.uid));
    dlg.resize(680, 540);
    auto* vbox = new QVBoxLayout(&dlg);
    auto* view = new QTextBrowser(&dlg);

    QString diaryHtml;
    if (p.diaries.isEmpty()) {
        diaryHtml = QStringLiteral("<p style='color:#94a3b8;'>暂未发布游记</p>");
    } else {
        for (const auto& d : p.diaries) {
            diaryHtml += QStringLiteral("<p>• <b>%1</b>（📍 %2 · 🔥 %3 · ★ %4）</p>")
                             .arg(d.title.toHtmlEscaped(), d.destination.toHtmlEscaped())
                             .arg(d.views)
                             .arg(d.avgRating, 0, 'f', 1);
        }
    }
    QString commHtml;
    if (p.comments.isEmpty()) {
        commHtml = QStringLiteral("<p style='color:#94a3b8;'>暂无公开评论</p>");
    } else {
        for (const auto& c : p.comments) {
            commHtml += QStringLiteral("<p>• 评《%1》：%2 <span style='color:#94a3b8;'>(%3)</span></p>")
                            .arg(c.diaryTitle.toHtmlEscaped(), c.content.toHtmlEscaped(), c.date.toHtmlEscaped());
        }
    }

    const QString html = QStringLiteral(
        "<div style='font-family:Microsoft YaHei UI;color:#1e293b;'>"
        "<table width='100%' cellpadding='12' bgcolor='#1e3a8a'><tr><td>"
        "<span style='color:#fff;font-size:16px;font-weight:bold;'>%1（UID #%2）</span><br/>"
        "<span style='color:#dbeafe;font-size:12px;'>粉丝 %3 · 关注 %4 · 标签：%5</span>"
        "</td></tr></table>"
        "<h4>📝 发布的游记（%6）</h4>%7"
        "<h4>💬 发布的评论（%8）</h4>%9"
        "</div>")
                             .arg(p.name.toHtmlEscaped())
                             .arg(p.uid)
                             .arg(p.followerCount)
                             .arg(p.followingCount)
                             .arg(p.interests.isEmpty() ? QStringLiteral("未填写") : p.interests.join(QStringLiteral("、")).toHtmlEscaped())
                             .arg(p.diaries.size())
                             .arg(diaryHtml)
                             .arg(p.comments.size())
                             .arg(commHtml);
    view->setHtml(html);
    vbox->addWidget(view, 1);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    vbox->addWidget(bb);
    dlg.exec();
}

void CommunityHubPage::onToggleFollow() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一位旅友。"));
        return;
    }
    if (session_ == nullptr || !session_->isLoggedIn()) {
        QMessageBox::information(this, QStringLiteral("需要登录"), QStringLiteral("请先登录账号后再关注旅友。"));
        emit loginRequested();
        return;
    }
    const auto& u = cachedUsers_[row];
    if (u.isMe) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("不能关注自己。"));
        return;
    }
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) return;
    QString err;
    if (!store->setFollowUser(u.uid, !u.isFollowing, nullptr, &err)) {
        QMessageBox::warning(this, QStringLiteral("操作失败"), err);
        return;
    }
    refreshTravelers(false);
}

void CommunityHubPage::onStartChat() {
    const int row = usersTable_->currentRow();
    if (row < 0 || row >= cachedUsers_.size()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先选择一位旅友。"));
        return;
    }
    if (session_ == nullptr || !session_->isLoggedIn()) {
        QMessageBox::information(this, QStringLiteral("需要登录"), QStringLiteral("请先登录账号后再发送私信。"));
        emit loginRequested();
        return;
    }
    const auto& u = cachedUsers_[row];
    if (u.isMe) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("不能给自己发送私信。"));
        return;
    }
    loadChatWith(u.uid, u.name, true);
    msgInput_->setFocus();
}

void CommunityHubPage::onSendMessage() {
    if (activePeerUid_ <= 0) return;
    const QString text = msgInput_->text().trimmed();
    if (text.isEmpty()) return;
    travel::net::RemoteStore* store = nullptr;
    if (!ensureOnline(&store)) return;
    bool filtered = false;
    QString err;
    if (!store->sendDirectMessage(activePeerUid_, text, nullptr, &filtered, &err)) {
        QMessageBox::warning(this, QStringLiteral("私信发送被拒绝"), err);
        return;
    }
    msgInput_->clear();
    loadChatWith(activePeerUid_, activePeerName_, false);
    refreshConversations(false);
    if (filtered) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("私信已发送，触发打码规则的敏感词已自动替换为 ***。"));
    }
}

void CommunityHubPage::onSwitchServer() {
    if (session_ == nullptr) return;
    const QString currentUrl =
        (session_->remoteStore() != nullptr) ? session_->remoteStore()->config().baseUrl
                                             : QStringLiteral("http://127.0.0.1:8710");
    bool ok = false;
    const QString target = QInputDialog::getText(
        this, QStringLiteral("切换平台互通服务器"),
        QStringLiteral("输入平台后端地址（本机 http://127.0.0.1:8710，或局域网主机/云服务器 http://<IP>:8710）："),
        QLineEdit::Normal, currentUrl, &ok).trimmed();
    if (!ok || target.isEmpty()) return;

    QString err;
    if (!session_->connectToServer(target, &err)) {
        QMessageBox::warning(this, QStringLiteral("连接失败"), err);
        return;
    }
    refreshAll();
    QMessageBox::information(this, QStringLiteral("已切换平台服务器"),
                             QStringLiteral("已成功接入 %1，并已保存为默认平台地址！").arg(target));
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
        const qint64 mRev = static_cast<qint64>(obj.value(QStringLiteral("messagesRev")).toDouble());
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
