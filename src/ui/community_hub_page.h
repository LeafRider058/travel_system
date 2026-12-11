// src/ui/community_hub_page.h
// 旅友广场与多端用户互通平台页（Qt 6 原生界面）
//
// 所有注册用户（不论来自桌面客户端还是 Web 社区）实时汇聚在同一服务端：
//   1. 顶部平台互联横幅：显示当前连接的服务器地址与局域网共享地址（供多台电脑/手机直连），
//      支持一键切换本机 / 局域网 / 云端服务器地址，以及一键打开 Web 社区（/community）；
//   2. Tab 1 旅友名录与关注互通：实时检索平台真实用户、查看公开主页（游记/评论/兴趣）、
//      一键关注/取消关注、发起私信；
//   3. Tab 2 旅友私信实时聊天：多用户站内私信会话与 2.5s 自动实时拉取，受全站禁言与违禁词规则保护。
#pragma once

#include <QVector>
#include <QWidget>

#include "remote_store.h"

class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkAccessManager;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QTextBrowser;
class QTimer;

namespace travel::ui {

class UserSession;

class CommunityHubPage : public QWidget {
    Q_OBJECT

public:
    explicit CommunityHubPage(UserSession* session, QWidget* parent = nullptr);

    void refreshAll();

signals:
    void loginRequested();

private:
    QWidget* createHeaderCard();
    QWidget* createTravelersTab();
    QWidget* createMessagesTab();

    bool ensureOnline(travel::net::RemoteStore** outStore, QString* outErr = nullptr) const;
    void refreshServerInfo();
    void refreshTravelers(bool interactive = false);
    void refreshConversations(bool interactive = false);
    // 用 cachedConvs_ 重绘会话列表与「未读」页签角标（不发网络请求，不触发聊天重载），
    // 返回未读总数
    int syncConversationUi();
    void loadChatWith(int peerUid, const QString& peerName, bool switchToChat = false);

    void onInspectProfile();
    void onToggleFollow();
    void onStartChat();
    void onSendMessage();
    void onSwitchServer();
    void onOpenWebCommunity();
    void pollLiveSync();

    UserSession* session_ = nullptr;

    QLabel* serverPill_ = nullptr;
    QLabel* lanShareLabel_ = nullptr;
    QTabWidget* tabs_ = nullptr;

    // Tab 1: 旅友名录
    QLineEdit* searchInput_ = nullptr;
    QTableWidget* usersTable_ = nullptr;
    QVector<travel::net::CommunityUserItem> cachedUsers_;

    // Tab 2: 站内私信
    QListWidget* convList_ = nullptr;
    QLabel* chatHeaderLabel_ = nullptr;
    QTextBrowser* chatBrowser_ = nullptr;
    QLineEdit* msgInput_ = nullptr;
    QPushButton* emojiBtn_ = nullptr;
    QPushButton* sendBtn_ = nullptr;
    QVector<travel::net::ConversationItem> cachedConvs_;
    int activePeerUid_ = 0;
    QString activePeerName_;
    // 只在「刚切进旅友广场」时自动落到私信页（有未读通知时），
    // 心跳刷新不抢用户正在看的旅友名录
    bool pendingInboxJump_ = false;

    // 实时同步心跳
    QNetworkAccessManager* syncNam_ = nullptr;
    QTimer* liveSyncTimer_ = nullptr;
    bool syncProbeInFlight_ = false;
    qint64 lastUsersRev_ = 0;
    qint64 lastMessagesRev_ = 0;
};

}  // namespace travel::ui
