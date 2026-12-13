// src/ui/community_hub_page.h
// 旅友广场与主流社交体验互通中心（Qt 6 原生界面）
//
// 全面升级为现代社交桌面端体验（融合小红书发现页 + 微信/Telegram 实时私信）：
//   1. 顶部艺术化星轨横幅：实时节点状态、社区活跃概览、一键打开 Web 社区与切换节点；
//   2. 滑动分段导航：『发现旅友（总数）』与『消息私信（实时未读红点）』无缝切换；
//   3. 发现旅友：实时检索 + 智能筛选胶囊（全部 / 已关注 / 同好推荐 / 活跃创作者）+ 排序 +
//      响应卡片网格（圆形头像、活跃态、共同兴趣标签、动效一键关注、一键私信）+
//      页内右侧「旅友主页抽屉」（艺术封面、游记与评论双栏，告别生硬模态弹窗）；
//   4. 消息私信：左侧微信风会话列表（本地筛选、全部/未读切换、相对时间、未读红点胶囊），
//      右侧原生气泡聊天流（分组时间条、互动通知金卡、头像直达主页、已读回执、破冰快捷语、
//      Enter 发送 / Shift+Enter 换行与常用表情面板），2.5s 无闪烁实时同步。
#pragma once

#include <QHash>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "remote_store.h"

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace travel::ui {

class ChatComposerEdit;
class ConversationRowWidget;
class ElidedLabel;
class FollowPillButton;
class SocialHeroHeader;
class SocialSegmentBar;
class TravelerCardWidget;
class TravelerProfilePanel;
class UserSession;

class CommunityHubPage : public QWidget {
    Q_OBJECT

public:
    explicit CommunityHubPage(UserSession* session, QWidget* parent = nullptr);

    void refreshAll();
    void showMessagesTab();

signals:
    void loginRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    enum class DiscoverFilter { All, Following, SharedInterests, ActiveCreators };
    enum class DiscoverSort { Recommended, Followers, RecentActive };

    QWidget* createDiscoverPage();
    QWidget* createMessagesPage();

    bool ensureOnline(travel::net::RemoteStore** outStore, QString* outErr = nullptr) const;
    QPixmap avatarFor(int uid, const QString& name, int size) const;
    QStringList currentUserInterests() const;
    QStringList sharedInterestsWith(const travel::net::CommunityUserItem& u) const;
    const travel::net::CommunityUserItem* findCachedUser(int uid) const;

    void refreshServerInfo();
    void refreshTravelers(bool interactive = false);
    void rebuildTravelerGrid();
    void updateFilterChipCounts();
    void updateHeaderStats();
    void openProfileInDrawer(int uid);

    void refreshConversations(bool interactive = false);
    int syncConversationUi();
    void loadChatWith(int peerUid, const QString& peerName, bool switchToChat = false,
                      bool forceRebuild = false);
    void rebuildChatStream(const QVector<travel::net::DirectMessageItem>& msgs);
    void updateChatHeaderFollowState();
    void updateSendButtonVisual();

    void handleToggleFollow(int targetUid);
    void handleStartChat(int targetUid, const QString& targetName);
    void onSendMessage();
    void sendTextMessage(const QString& text);
    void onSwitchServer();
    void onOpenWebCommunity();
    void pollLiveSync();

    UserSession* session_ = nullptr;

    // 顶部横幅与分段切换
    SocialHeroHeader* heroHeader_ = nullptr;
    SocialSegmentBar* segmentBar_ = nullptr;
    QWidget* guestHintBar_ = nullptr;
    QStackedWidget* mainStack_ = nullptr;

    // Page 0: 发现旅友
    QLineEdit* searchInput_ = nullptr;
    QTimer* searchDebounceTimer_ = nullptr;
    QPushButton* filterAllBtn_ = nullptr;
    QPushButton* filterFollowingBtn_ = nullptr;
    QPushButton* filterSharedBtn_ = nullptr;
    QPushButton* filterActiveBtn_ = nullptr;
    QComboBox* sortCombo_ = nullptr;
    QScrollArea* cardsScroll_ = nullptr;
    QWidget* cardsHost_ = nullptr;
    QGridLayout* cardsGrid_ = nullptr;
    TravelerProfilePanel* profilePanel_ = nullptr;
    QVector<travel::net::CommunityUserItem> cachedUsers_;
    QHash<int, TravelerCardWidget*> cardWidgets_;
    DiscoverFilter activeFilter_ = DiscoverFilter::All;
    DiscoverSort activeSort_ = DiscoverSort::Recommended;
    int selectedProfileUid_ = 0;
    bool profileDrawerClosedByUser_ = false;

    // Page 1: 消息私信
    QLineEdit* convSearchInput_ = nullptr;
    QPushButton* convAllBtn_ = nullptr;
    QPushButton* convUnreadBtn_ = nullptr;
    bool convUnreadOnly_ = false;
    QScrollArea* convScroll_ = nullptr;
    QVBoxLayout* convListLayout_ = nullptr;
    QHash<int, ConversationRowWidget*> convRowWidgets_;
    QVector<travel::net::ConversationItem> cachedConvs_;

    QStackedWidget* chatPaneStack_ = nullptr;
    QLabel* chatPeerAvatar_ = nullptr;
    ElidedLabel* chatPeerName_ = nullptr;
    QLabel* chatPeerSub_ = nullptr;
    FollowPillButton* chatFollowBtn_ = nullptr;
    QPushButton* chatProfileBtn_ = nullptr;
    QScrollArea* chatScroll_ = nullptr;
    QWidget* chatStreamHost_ = nullptr;
    QVBoxLayout* chatStreamLayout_ = nullptr;
    ChatComposerEdit* msgInput_ = nullptr;
    QPushButton* emojiBtn_ = nullptr;
    QPushButton* quickReplyBtn_ = nullptr;
    QPushButton* sendBtn_ = nullptr;

    int activePeerUid_ = 0;
    QString activePeerName_;
    QString lastRenderedChatSig_;
    bool pendingInboxJump_ = false;

    // 实时同步心跳
    QNetworkAccessManager* syncNam_ = nullptr;
    QTimer* liveSyncTimer_ = nullptr;
    bool syncProbeInFlight_ = false;
    qint64 lastUsersRev_ = 0;
    qint64 lastMessagesRev_ = 0;
};

}  // namespace travel::ui
