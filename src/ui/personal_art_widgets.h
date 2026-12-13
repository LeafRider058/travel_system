// src/ui/personal_art_widgets.h
// 个人中心现代视觉组件库（艺术化身份横幅 / 可点击数据卡 / 滑动分段导航 / 景点卡片 / 可视化主题选择卡 / 密码强度条）
#pragma once

#include <QColor>
#include <QFrame>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QVariantAnimation;

namespace travel::ui {

class ElidedLabel;

enum class ProfileIconKind {
    Camera,
    Settings,
    Logout,
    Sun,
    Moon,
    Monitor,
    Tag,
    HeartFilled,
    HeartOutline,
    Footprint,
    Sparkle,
    Shield,
    Lock,
    Eye,
    EyeOff,
    Compass,
    ArrowRight,
    Check,
    Close,
    Folder,
    Copy,
    Key,
    Refresh,
    Users,
    Diary,
    Plus,
    Back,
};

QPixmap makeProfileIconPixmap(ProfileIconKind kind, int sizePx, const QColor& color);

// ---------------------------------------------------------------------------
// 1. 顶部艺术化个人身份横幅（山海剪影 + 罗盘星环 + 头像编辑角标 + 旅者等级 + 一键切主题）
// ---------------------------------------------------------------------------
class ProfileHeroBanner : public QWidget {
    Q_OBJECT

public:
    explicit ProfileHeroBanner(QWidget* parent = nullptr);

    void setUserData(const QPixmap& avatar,
                     bool hasCustomAvatar,
                     const QString& name,
                     int uid,
                     bool isAdmin,
                     const QString& rankText,
                     const QString& metaLine,
                     bool isRemote);
    void setAvatarFeedback(const QString& text);

signals:
    void changeAvatarClicked();
    void resetAvatarClicked();
    void toggleThemeClicked();
    void settingsClicked();
    void logoutClicked();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void syncThemeToggleButton();

    QPushButton* avatarBtn_ = nullptr;
    QLabel* cameraBadge_ = nullptr;
    QPushButton* resetAvatarBtn_ = nullptr;
    QLabel* avatarTip_ = nullptr;
    QLabel* nameLabel_ = nullptr;
    QLabel* roleBadge_ = nullptr;
    QLabel* rankBadge_ = nullptr;
    QLabel* syncBadge_ = nullptr;
    QLabel* metaLabel_ = nullptr;
    QPushButton* themeQuickBtn_ = nullptr;
    QPushButton* settingsBtn_ = nullptr;
    QPushButton* logoutBtn_ = nullptr;
};

// ---------------------------------------------------------------------------
// 2. 可点击数据概览卡片（悬停光晕 + 矢量徽章 + 跳转提示）
// ---------------------------------------------------------------------------
class ProfileStatTile : public QFrame {
    Q_OBJECT

public:
    explicit ProfileStatTile(ProfileIconKind iconKind,
                             const QString& title,
                             const QColor& accent,
                             QWidget* parent = nullptr);

    void setValue(const QString& value, const QString& subHint = QString());

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void animateHover(qreal target);

    QColor accent_;
    qreal hoverP_ = 0.0;
    QVariantAnimation* hoverAnim_ = nullptr;
    QLabel* valueLabel_ = nullptr;
    QLabel* subLabel_ = nullptr;
};

// ---------------------------------------------------------------------------
// 3. 个人中心滑动分段导航条（支持 5 个功能子页 + 动态计数徽章）
// ---------------------------------------------------------------------------
class ProfileTabBar : public QWidget {
    Q_OBJECT

public:
    struct TabSpec {
        ProfileIconKind icon;
        QString title;
        int badgeCount = -1;
    };

    explicit ProfileTabBar(const QVector<TabSpec>& tabs, QWidget* parent = nullptr);

    int currentIndex() const { return currentIndex_; }
    void setCurrentIndex(int index, bool animate = true);
    void setBadgeCount(int index, int count);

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

    QVector<TabSpec> tabs_;
    int currentIndex_ = 0;
    int hoverIndex_ = -1;
    qreal slidePos_ = 0.0;
    QVariantAnimation* slideAnim_ = nullptr;
};

// ---------------------------------------------------------------------------
// 4. 收藏 / 足迹景点卡片（地区/分类/评分 + 一键收藏切换 + 一键跳转详情）
// ---------------------------------------------------------------------------
class SpotRecordCard : public QFrame {
    Q_OBJECT

public:
    struct Data {
        int poiUid = -1;
        int orderNum = 0;  // >0 时显示足迹序号徽章
        QString name;
        QString region;
        QString category;
        QStringList tags;
        double rating = 0.0;
        bool isFavorite = false;
    };

    explicit SpotRecordCard(const Data& data, QWidget* parent = nullptr);

signals:
    void openSpotClicked(const QString& name);
    void toggleFavoriteClicked(int poiUid);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    void animateHover(qreal target);

    Data data_;
    qreal hoverP_ = 0.0;
    QVariantAnimation* hoverAnim_ = nullptr;
};

// ---------------------------------------------------------------------------
// 5. 设置页可视化主题预览选择卡（浅色 / 深色 / 跟随系统）
// ---------------------------------------------------------------------------
class ThemeChoiceCard : public QFrame {
    Q_OBJECT

public:
    enum class PreviewKind { Light, Dark, System };

    explicit ThemeChoiceCard(PreviewKind kind,
                             const QString& title,
                             const QString& subtitle,
                             QWidget* parent = nullptr);

    void setSelected(bool selected);
    bool isSelected() const { return selected_; }

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    PreviewKind kind_;
    QString title_;
    QString subtitle_;
    bool selected_ = false;
    bool hovered_ = false;
};

// ---------------------------------------------------------------------------
// 6. 密码安全强度实时指示条
// ---------------------------------------------------------------------------
class PasswordStrengthBar : public QWidget {
    Q_OBJECT

public:
    explicit PasswordStrengthBar(QWidget* parent = nullptr);

    void evaluate(const QString& password);
    QSize sizeHint() const override { return QSize(220, 22); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int level_ = 0;  // 0=空 1=弱 2=中 3=强
    QString label_;
};

}  // namespace travel::ui
