// src/ui/community_art_widgets.h
// 旅友广场艺术化与主流社交体验组件集合（发现旅友卡片 / 主页抽屉 / 微信风气泡聊天 / 动效关注按钮）
#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QFrame>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QString>
#include <QVector>
#include <QWidget>

#include "remote_store.h"

class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class QVariantAnimation;

namespace travel::ui {

class ElidedLabel;

// ---------------------------------------------------------------------------
// 社交时间与矢量图标工具
// ---------------------------------------------------------------------------
QString formatRelativeSocialTime(qint64 epochSec);
QString formatChatDividerTime(qint64 epochSec);

enum class SocialIconKind {
    Discover,
    Message,
    Send,
    Globe,
    Server,
    Refresh,
    Search,
    Bell,
    Sparkle,
    Profile,
    Close,
    Bolt,
    HeartFilled,
    Check,
    Plus,
    ChatBubble,
};

QPixmap makeSocialIconPixmap(SocialIconKind kind, int sizePx, const QColor& color);

// ---------------------------------------------------------------------------
// 1. 顶部艺术化社交广场横幅（深海渐变 + 星轨旅友连线插画 + 在线节点状态）
// ---------------------------------------------------------------------------
class SocialHeroHeader : public QWidget {
    Q_OBJECT

public:
    explicit SocialHeroHeader(QWidget* parent = nullptr);

    void setServerStatus(bool online, const QString& pillText, const QString& detailTooltip,
                         const QString& subtitleText);
    void setCommunityStats(int totalUsers, int followingCount, int unreadCount);

signals:
    void switchServerClicked();
    void openWebClicked();
    void refreshClicked();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void applyRefreshButtonTheme();

    QLabel* serverPill_ = nullptr;
    QLabel* subtitleLabel_ = nullptr;
    QLabel* statsPill_ = nullptr;
    QPushButton* switchBtn_ = nullptr;
    QPushButton* webBtn_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    bool online_ = false;
};

// ---------------------------------------------------------------------------
// 2. 主流社交 App 分段切换条（滑动胶囊指示器 + 实时未读红点徽章）
// ---------------------------------------------------------------------------
class SocialSegmentBar : public QWidget {
    Q_OBJECT

public:
    explicit SocialSegmentBar(QWidget* parent = nullptr);

    int currentIndex() const { return currentIndex_; }
    void setCurrentIndex(int index, bool animate = true);
    void setDiscoverCount(int count);
    void setUnreadCount(int count);

signals:
    void currentChanged(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    QSize sizeHint() const override;

private:
    QRectF tabRect(int idx) const;

    int currentIndex_ = 0;
    int hoverIndex_ = -1;
    int discoverCount_ = 0;
    int unreadCount_ = 0;
    qreal slidePos_ = 0.0;
    QVariantAnimation* slideAnim_ = nullptr;
};

// ---------------------------------------------------------------------------
// 3. 动效关注胶囊按钮（未关注渐变蓝 / 已关注浅底悬停变「取消关注」 / 点击微粒子光晕）
// ---------------------------------------------------------------------------
class FollowPillButton : public QAbstractButton {
    Q_OBJECT

public:
    enum class State { NotFollowing, Following, Self };

    explicit FollowPillButton(QWidget* parent = nullptr);

    void setState(State state, bool animate = false);
    State state() const { return state_; }
    void setCompact(bool compact);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void animateHover(qreal target);
    void triggerBurst();

    State state_ = State::NotFollowing;
    bool compact_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    qreal hoverP_ = 0.0;
    qreal burstP_ = 0.0;
    QVariantAnimation* hoverAnim_ = nullptr;
    QVariantAnimation* burstAnim_ = nullptr;
};

// ---------------------------------------------------------------------------
// 4. 旅友社交卡片（圆形头像 + 活跃点/皇冠 + 共同兴趣标签 + 一键关注 + 一键私信）
// ---------------------------------------------------------------------------
class TravelerCardWidget : public QFrame {
    Q_OBJECT

public:
    explicit TravelerCardWidget(const travel::net::CommunityUserItem& user,
                                const QPixmap& avatar,
                                const QStringList& sharedInterests,
                                bool selected,
                                QWidget* parent = nullptr);

    int uid() const { return user_.uid; }
    void setSelected(bool selected);
    void setFollowing(bool following, int followerCount, bool animate = false);

signals:
    void cardClicked(int uid);
    void followClicked(int uid);
    void chatClicked(int uid);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void animateHover(qreal target);

    travel::net::CommunityUserItem user_;
    bool selected_ = false;
    bool hasShared_ = false;
    qreal hoverP_ = 0.0;
    QVariantAnimation* hoverAnim_ = nullptr;
    FollowPillButton* followBtn_ = nullptr;
    QLabel* statsLabel_ = nullptr;
};

// ---------------------------------------------------------------------------
// 5. 旅友侧边主页抽屉面板（封面渐变 + 头像 + 关注/私信 + 兴趣云 + 游记/评论双栏）
// ---------------------------------------------------------------------------
class TravelerProfilePanel : public QFrame {
    Q_OBJECT

public:
    explicit TravelerProfilePanel(QWidget* parent = nullptr);

    void showLoading(const QString& userName);
    void showProfile(const travel::net::CommunityUserProfile& profile,
                     const QPixmap& avatar,
                     bool isMe,
                     const QStringList& sharedInterests);
    void showPlaceholder();
    void updateFollowState(bool isFollowing, int followerCount);
    int currentUid() const { return currentUid_; }

signals:
    void closeRequested();
    void followToggled(int uid, bool wantFollow);
    void startChatRequested(int uid, const QString& name);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void switchSubTab(int idx);
    void rebuildCoverAndBody(const travel::net::CommunityUserProfile& profile,
                             const QPixmap& avatar,
                             bool isMe,
                             const QStringList& sharedInterests);

    int currentUid_ = 0;
    QString currentName_;
    bool currentFollowing_ = false;
    bool currentIsMe_ = false;
    int activeSubTab_ = 0;

    QStackedWidget* stateStack_ = nullptr;
    QLabel* loadingLabel_ = nullptr;

    // 详情页内部控件
    QWidget* coverBanner_ = nullptr;
    QColor coverColorA_ = QColor("#1D4ED8");
    QColor coverColorB_ = QColor("#0EA5E9");
    QLabel* avatarLabel_ = nullptr;
    ElidedLabel* nameLabel_ = nullptr;
    QLabel* metaLabel_ = nullptr;
    FollowPillButton* followBtn_ = nullptr;
    QPushButton* chatBtn_ = nullptr;
    QLabel* statFollowers_ = nullptr;
    QLabel* statFollowing_ = nullptr;
    QLabel* statWorks_ = nullptr;
    QWidget* tagsContainer_ = nullptr;
    QPushButton* tabDiariesBtn_ = nullptr;
    QPushButton* tabCommentsBtn_ = nullptr;
    QStackedWidget* contentStack_ = nullptr;
    QVBoxLayout* diariesListLayout_ = nullptr;
    QVBoxLayout* commentsListLayout_ = nullptr;
};

// ---------------------------------------------------------------------------
// 6. 微信风会话列表行（圆形头像 + 通知角标 + 智能时间 + 省略摘要 + 红色未读胶囊）
// ---------------------------------------------------------------------------
class ConversationRowWidget : public QFrame {
    Q_OBJECT

public:
    explicit ConversationRowWidget(const travel::net::ConversationItem& conv,
                                   const QPixmap& avatar,
                                   bool selected,
                                   QWidget* parent = nullptr);

    int peerUid() const { return conv_.peerUid; }
    void setSelected(bool selected);

signals:
    void clicked(int peerUid);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    travel::net::ConversationItem conv_;
    bool selected_ = false;
    bool hovered_ = false;
    bool isNotice_ = false;
};

// ---------------------------------------------------------------------------
// 7. 微信/Telegram 风格聊天时间分割条 & 原生气泡消息组件
// ---------------------------------------------------------------------------
class ChatTimeDivider : public QWidget {
    Q_OBJECT

public:
    explicit ChatTimeDivider(qint64 epochSec, QWidget* parent = nullptr);
};

class ChatBubbleWidget : public QWidget {
    Q_OBJECT

public:
    explicit ChatBubbleWidget(const travel::net::DirectMessageItem& msg,
                              const QPixmap& avatar,
                              bool showSenderName,
                              bool showReadReceipt,
                              QWidget* parent = nullptr);

signals:
    void avatarClicked(int uid);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    bool isMine_ = false;
    bool isNotice_ = false;
    int senderUid_ = 0;
    QWidget* bubbleFrame_ = nullptr;
};

// ---------------------------------------------------------------------------
// 8. 社交 IM 多行输入框（Enter 发送，Shift+Enter 换行）
// ---------------------------------------------------------------------------
class ChatComposerEdit : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit ChatComposerEdit(QWidget* parent = nullptr);

signals:
    void sendRequested();

protected:
    void keyPressEvent(QKeyEvent* event) override;
};

}  // namespace travel::ui
