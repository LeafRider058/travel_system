#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QFrame>
#include <QLabel>
#include <QString>
#include <QWidget>
#include <vector>

#include "common/diary_types.h"

class QVariantAnimation;

namespace travel::ui {

// ---------------------------------------------------------------------------
// 游记主题艺术配色（按目的地与标签自动匹配旅行画刊色调）
// ---------------------------------------------------------------------------
struct DiaryMoodPalette {
    QString themeName;
    QColor gradStart;
    QColor gradMid;
    QColor gradEnd;
    QColor accent;
    QColor tagBg;
    QColor tagFg;
    int artPattern = 0;  // 0=山水层峦 1=古建飞檐弧 2=海浪潮汐 3=水乡烟雨 4=都市星轨 5=学院书卷
};

DiaryMoodPalette diaryMoodFor(const DiaryEntry& entry);

// 自绘高精度矢量图标辅助（供卡片与正文徽章复用）
QPixmap makeVectorStarPixmap(int sizePx, const QColor& color);
QPixmap makeVectorFlamePixmap(int sizePx, const QColor& color);
QPixmap makeVectorCommentPixmap(int sizePx, const QColor& color);
QPixmap makeVectorPinPixmap(int sizePx, const QColor& color);

// ---------------------------------------------------------------------------
// 单行自动省略号标签（根据真实可用宽度做 Qt::ElideRight，彻底杜绝半字裁切）
// ---------------------------------------------------------------------------
class ElidedLabel : public QLabel {
    Q_OBJECT
public:
    explicit ElidedLabel(const QString& text = QString(), QWidget* parent = nullptr);
    void setFullText(const QString& text);
    QString fullText() const { return fullText_; }
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString fullText_;
};

// ---------------------------------------------------------------------------
// 精美矢量互动胶囊按钮：点赞 / 点踩 / 回复
// - 纯 QPainterPath 矢量精绘图标（抗锯齿、圆角线端、激活态渐变实心）
// - 悬停柔和色晕过渡（200ms OutCubic）
// - 点击物理微动效 + 粒子/波纹光晕（320ms OutCubic，严格尊重 motion::enabled()）
// ---------------------------------------------------------------------------
class ReactionPillButton : public QAbstractButton {
    Q_OBJECT

public:
    enum class Kind { Like, Dislike, Reply };

    explicit ReactionPillButton(Kind kind, QWidget* parent = nullptr);

    Kind kind() const { return kind_; }
    void setCount(int count);
    int count() const { return count_; }
    void setActive(bool active, bool animate = false);
    bool isActive() const { return active_; }
    void setCustomLabel(const QString& label);
    void triggerBurst();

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
    void drawLikeIcon(QPainter& p, const QPointF& center, qreal size, bool filled, const QColor& stroke,
                      const QColor& fillA, const QColor& fillB) const;
    void drawDislikeIcon(QPainter& p, const QPointF& center, qreal size, bool filled, const QColor& stroke,
                         const QColor& fillA, const QColor& fillB) const;
    void drawReplyIcon(QPainter& p, const QPointF& center, qreal size, bool filled, const QColor& stroke,
                       const QColor& fillA, const QColor& fillB) const;

    Kind kind_ = Kind::Like;
    int count_ = 0;
    bool active_ = false;
    bool pressed_ = false;
    QString customLabel_;
    qreal hoverP_ = 0.0;
    qreal burstP_ = 0.0;
    QVariantAnimation* hoverAnim_ = nullptr;
    QVariantAnimation* burstAnim_ = nullptr;
};

// ---------------------------------------------------------------------------
// 杂志画刊级游记头部横幅：按目的地主题自绘渐变 + 山水/指南针艺术线条装饰
// ---------------------------------------------------------------------------
class DiaryHeroBanner : public QWidget {
    Q_OBJECT

public:
    explicit DiaryHeroBanner(const DiaryEntry& entry,
                             const QPixmap& authorAvatar,
                             const QString& ipBadge,
                             const QString& sourceBadge,
                             QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    DiaryMoodPalette mood_;
};

// ---------------------------------------------------------------------------
// 左侧艺术感游记卡片：主题色竖向装饰脊 + 平滑悬停晕染 + 零截断排版
// ---------------------------------------------------------------------------
class DiaryFeedCardWidget : public QFrame {
    Q_OBJECT

public:
    explicit DiaryFeedCardWidget(const DiaryEntry& entry,
                                 bool selected,
                                 const QPixmap& authorAvatar,
                                 QWidget* parent = nullptr);

    void setSelected(bool selected);
    bool isSelected() const { return selected_; }
    void updateViews(int views);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void animateHover(qreal target);

    DiaryMoodPalette mood_;
    bool selected_ = false;
    qreal hoverP_ = 0.0;
    QVariantAnimation* hoverAnim_ = nullptr;
    QLabel* viewsLabel_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    ElidedLabel* excerptLabel_ = nullptr;
    QLabel* metaLabel_ = nullptr;
};

// ---------------------------------------------------------------------------
// 互动式五星评分组件（支持 0.5 分精细点选、悬停弹性放大、点击星芒与诗意评语）
// ---------------------------------------------------------------------------
class StarRatingBar : public QWidget {
    Q_OBJECT

public:
    explicit StarRatingBar(QWidget* parent = nullptr);

    double rating() const { return rating_; }
    void setRating(double value);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void ratingChanged(double rating);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    double valueAtX(qreal x) const;
    QString captionFor(double val) const;
    void triggerPulse(int starIndex);

    double rating_ = 5.0;
    double hoverRating_ = -1.0;
    int pulseStar_ = -1;
    qreal pulseP_ = 0.0;
    QVariantAnimation* pulseAnim_ = nullptr;
};

// ---------------------------------------------------------------------------
// 轻盈渐变压缩率进度条
// ---------------------------------------------------------------------------
class EditorialProgressBar : public QWidget {
    Q_OBJECT
public:
    explicit EditorialProgressBar(double ratio, const QColor& accent, QWidget* parent = nullptr);
    QSize sizeHint() const override { return QSize(180, 8); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double ratio_ = 0.5;
    QColor accent_;
};

}  // namespace travel::ui
