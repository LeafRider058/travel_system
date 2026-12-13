// src/ui/community_art_widgets.cpp
#include "community_art_widgets.h"

#include <QDate>
#include <QDateTime>
#include <QEnterEvent>
#include <QEvent>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

#include "diary_art_widgets.h"
#include "motion.h"
#include "theme.h"

namespace travel::ui {

namespace {

constexpr qreal kPi = 3.14159265358979323846;

QColor mixColor(const QColor& a, const QColor& b, qreal t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * t,
        a.greenF() + (b.greenF() - a.greenF()) * t,
        a.blueF() + (b.blueF() - a.blueF()) * t,
        a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

void clearLayoutItems(QLayout* layout) {
    if (!layout) return;
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        } else if (QLayout* child = item->layout()) {
            clearLayoutItems(child);
        }
        delete item;
    }
}

// 确定性封面色带（按 uid 分配画刊级旅行配色）
std::pair<QColor, QColor> coverPaletteForUid(int uid) {
    static const std::pair<QColor, QColor> kPalettes[] = {
        {QColor("#1E3A8A"), QColor("#0284C7")},  // 蔚蓝海湾
        {QColor("#312E81"), QColor("#7C3AED")},  // 紫霞星夜
        {QColor("#065F46"), QColor("#0D9488")},  // 青山松影
        {QColor("#9A3412"), QColor("#EA580C")},  // 落日丹霞
        {QColor("#155E75"), QColor("#06B6D4")},  // 湖光雪峰
        {QColor("#4C1D95"), QColor("#EC4899")},  // 绯樱暮色
    };
    const int idx = std::abs(uid) % 6;
    return kPalettes[idx];
}

// 可点击的头像标签（聊天里点击对方头像直达主页）
class ClickableAvatarLabel : public QLabel {
public:
    explicit ClickableAvatarLabel(QWidget* parent = nullptr) : QLabel(parent) {}
    std::function<void()> onClick;

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && onClick) {
            onClick();
            event->accept();
            return;
        }
        QLabel::mousePressEvent(event);
    }
};

// 封面自绘面板（Profile Drawer 顶部）
class ProfileCoverWidget : public QWidget {
public:
    explicit ProfileCoverWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedHeight(86);
        ThemeManager::instance().markDarkScope(this);
    }

    void setPaletteColors(const QColor& a, const QColor& b) {
        cA_ = a;
        cB_ = b;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = rect();
        QPainterPath clip;
        clip.addRoundedRect(r.adjusted(0, 0, 0, 12), 14, 14);
        p.setClipPath(clip);

        QLinearGradient grad(0, 0, r.width(), r.height());
        grad.setColorAt(0.0, cA_);
        grad.setColorAt(1.0, cB_);
        p.fillRect(r, grad);

        // 柔和星光晕
        QRadialGradient glow(r.width() * 0.82, r.height() * 0.25, r.width() * 0.48);
        glow.setColorAt(0.0, QColor(255, 255, 255, 48));
        glow.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(r, glow);

        // 远山线条剪影
        QPainterPath ridge;
        ridge.moveTo(0, r.height());
        ridge.lineTo(0, r.height() * 0.70);
        ridge.cubicTo(r.width() * 0.22, r.height() * 0.42, r.width() * 0.42, r.height() * 0.78,
                      r.width() * 0.65, r.height() * 0.54);
        ridge.cubicTo(r.width() * 0.80, r.height() * 0.38, r.width() * 0.90, r.height() * 0.62,
                      r.width(), r.height() * 0.52);
        ridge.lineTo(r.width(), r.height());
        ridge.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 28));
        p.drawPath(ridge);
    }

private:
    QColor cA_ = QColor("#1E3A8A");
    QColor cB_ = QColor("#0284C7");
};

// 自定义圆角气泡容器（带左右不对称圆角，模拟微信/iMessage 对话气泡）
class SpeechBubbleFrame : public QFrame {
public:
    SpeechBubbleFrame(bool isMine, bool isNotice, QWidget* parent = nullptr)
        : QFrame(parent), isMine_(isMine), isNotice_(isNotice) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
                qOverload<>(&QWidget::update));
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const bool dark = ThemeManager::instance().isDark();
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

        // 不对称气泡角：发言人一侧上角微收(5px)，其余三角饱满圆润(15px)
        const qreal R = 15.0;
        const qreal rSmall = isNotice_ ? 14.0 : 5.0;
        const qreal tl = (!isMine_ && !isNotice_) ? rSmall : R;
        const qreal tr = (isMine_ && !isNotice_) ? rSmall : R;
        const qreal br = R;
        const qreal bl = R;

        QPainterPath path;
        path.moveTo(r.left() + tl, r.top());
        path.lineTo(r.right() - tr, r.top());
        path.quadTo(r.right(), r.top(), r.right(), r.top() + tr);
        path.lineTo(r.right(), r.bottom() - br);
        path.quadTo(r.right(), r.bottom(), r.right() - br, r.bottom());
        path.lineTo(r.left() + bl, r.bottom());
        path.quadTo(r.left(), r.bottom(), r.left(), r.bottom() - bl);
        path.lineTo(r.left(), r.top() + tl);
        path.quadTo(r.left(), r.top(), r.left() + tl, r.top());
        path.closeSubpath();

        if (isNotice_) {
            QLinearGradient g(r.topLeft(), r.bottomRight());
            if (dark) {
                g.setColorAt(0.0, QColor(120, 53, 15, 110));
                g.setColorAt(1.0, QColor(69, 26, 3, 120));
            } else {
                g.setColorAt(0.0, QColor("#FFFBEB"));
                g.setColorAt(1.0, QColor("#FEF3C7"));
            }
            p.setBrush(g);
            p.setPen(QPen(dark ? QColor(245, 158, 11, 110) : QColor("#FCD34D"), 1.0));
            p.drawPath(path);
        } else if (isMine_) {
            QLinearGradient g(r.topLeft(), r.bottomRight());
            if (dark) {
                g.setColorAt(0.0, QColor("#2563EB"));
                g.setColorAt(1.0, QColor("#1D4ED8"));
            } else {
                g.setColorAt(0.0, QColor("#2563EB"));
                g.setColorAt(1.0, QColor("#3B82F6"));
            }
            p.setBrush(g);
            p.setPen(Qt::NoPen);
            p.drawPath(path);
        } else {
            p.setBrush(dark ? QColor("#1E293B") : QColor("#FFFFFF"));
            p.setPen(QPen(dark ? QColor("#334155") : QColor("#E2E8F0"), 1.0));
            p.drawPath(path);
        }
    }

private:
    bool isMine_ = false;
    bool isNotice_ = false;
};

}  // namespace

// ---------------------------------------------------------------------------
// 社交时间与矢量图标工具
// ---------------------------------------------------------------------------
QString formatRelativeSocialTime(qint64 epochSec) {
    if (epochSec <= 0) return QStringLiteral("刚刚");
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(epochSec);
    const qint64 diff = dt.secsTo(now);
    if (diff < 60) return QStringLiteral("刚刚");
    if (diff < 3600) return QStringLiteral("%1分钟前").arg(diff / 60);
    if (dt.date() == now.date()) return dt.toString(QStringLiteral("HH:mm"));
    if (dt.date() == now.date().addDays(-1)) return QStringLiteral("昨天");
    if (dt.date().year() == now.date().year()) return dt.toString(QStringLiteral("MM-dd"));
    return dt.toString(QStringLiteral("yyyy-MM-dd"));
}

QString formatChatDividerTime(qint64 epochSec) {
    if (epochSec <= 0) return QString();
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(epochSec);
    if (dt.date() == now.date()) {
        return QStringLiteral("今天 %1").arg(dt.toString(QStringLiteral("HH:mm")));
    }
    if (dt.date() == now.date().addDays(-1)) {
        return QStringLiteral("昨天 %1").arg(dt.toString(QStringLiteral("HH:mm")));
    }
    if (dt.date().year() == now.date().year()) {
        return dt.toString(QStringLiteral("M月d日 HH:mm"));
    }
    return dt.toString(QStringLiteral("yyyy年M月d日 HH:mm"));
}

QPixmap makeSocialIconPixmap(SocialIconKind kind, int sizePx, const QColor& color) {
    const int S = sizePx * 2;
    QPixmap pm(S, S);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal u = S / 24.0;
    QPen pen(color, std::max(1.8, 1.9 * u), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (kind) {
        case SocialIconKind::Discover: {
            // 双人社交轮廓
            p.drawEllipse(QPointF(9.5 * u, 8.2 * u), 3.4 * u, 3.4 * u);
            QPainterPath body1;
            body1.moveTo(3.5 * u, 19.2 * u);
            body1.cubicTo(3.5 * u, 14.8 * u, 15.5 * u, 14.8 * u, 15.5 * u, 19.2 * u);
            p.drawPath(body1);
            p.drawEllipse(QPointF(16.6 * u, 9.2 * u), 2.5 * u, 2.5 * u);
            QPainterPath body2;
            body2.moveTo(15.2 * u, 14.6 * u);
            body2.cubicTo(18.6 * u, 14.6 * u, 20.6 * u, 16.5 * u, 20.6 * u, 19.0 * u);
            p.drawPath(body2);
            break;
        }
        case SocialIconKind::Message:
        case SocialIconKind::ChatBubble: {
            QPainterPath bubble;
            bubble.addRoundedRect(QRectF(3.2 * u, 4.2 * u, 17.6 * u, 13.0 * u), 4.2 * u, 4.2 * u);
            p.drawPath(bubble);
            QPainterPath tail;
            tail.moveTo(8.0 * u, 17.2 * u);
            tail.lineTo(5.8 * u, 20.4 * u);
            tail.lineTo(11.6 * u, 17.2 * u);
            p.drawPath(tail);
            if (kind == SocialIconKind::Message) {
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawEllipse(QPointF(8.6 * u, 10.7 * u), 1.15 * u, 1.15 * u);
                p.drawEllipse(QPointF(12.0 * u, 10.7 * u), 1.15 * u, 1.15 * u);
                p.drawEllipse(QPointF(15.4 * u, 10.7 * u), 1.15 * u, 1.15 * u);
            }
            break;
        }
        case SocialIconKind::Send: {
            QPainterPath plane;
            plane.moveTo(3.2 * u, 11.4 * u);
            plane.lineTo(20.6 * u, 3.8 * u);
            plane.lineTo(15.2 * u, 20.4 * u);
            plane.lineTo(11.4 * u, 13.4 * u);
            plane.closeSubpath();
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawPath(plane);
            p.setPen(QPen(QColor(255, 255, 255, 160), 1.3 * u, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(11.4 * u, 13.4 * u), QPointF(19.0 * u, 5.4 * u));
            break;
        }
        case SocialIconKind::Globe: {
            p.drawEllipse(QPointF(12 * u, 12 * u), 8.2 * u, 8.2 * u);
            p.drawEllipse(QPointF(12 * u, 12 * u), 3.8 * u, 8.2 * u);
            p.drawLine(QPointF(4.0 * u, 12 * u), QPointF(20.0 * u, 12 * u));
            break;
        }
        case SocialIconKind::Server: {
            p.drawRoundedRect(QRectF(4 * u, 4.5 * u, 16 * u, 6 * u), 2.2 * u, 2.2 * u);
            p.drawRoundedRect(QRectF(4 * u, 13.5 * u, 16 * u, 6 * u), 2.2 * u, 2.2 * u);
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(7.5 * u, 7.5 * u), 1.1 * u, 1.1 * u);
            p.drawEllipse(QPointF(7.5 * u, 16.5 * u), 1.1 * u, 1.1 * u);
            break;
        }
        case SocialIconKind::Refresh: {
            p.drawArc(QRectF(4.6 * u, 4.6 * u, 14.8 * u, 14.8 * u), 40 * 16, 275 * 16);
            QPainterPath arrow;
            arrow.moveTo(19.6 * u, 4.6 * u);
            arrow.lineTo(19.6 * u, 9.6 * u);
            arrow.lineTo(14.6 * u, 9.6 * u);
            p.drawPath(arrow);
            break;
        }
        case SocialIconKind::Search: {
            p.drawEllipse(QPointF(10.6 * u, 10.6 * u), 6.2 * u, 6.2 * u);
            p.drawLine(QPointF(15.2 * u, 15.2 * u), QPointF(20.0 * u, 20.0 * u));
            break;
        }
        case SocialIconKind::Bell: {
            QPainterPath bell;
            bell.moveTo(6.2 * u, 15.8 * u);
            bell.lineTo(7.4 * u, 10.4 * u);
            bell.cubicTo(7.8 * u, 6.0 * u, 16.2 * u, 6.0 * u, 16.6 * u, 10.4 * u);
            bell.lineTo(17.8 * u, 15.8 * u);
            bell.closeSubpath();
            p.drawPath(bell);
            p.drawLine(QPointF(4.8 * u, 16.2 * u), QPointF(19.2 * u, 16.2 * u));
            p.drawArc(QRectF(9.6 * u, 16.2 * u, 4.8 * u, 4.2 * u), 180 * 16, 180 * 16);
            break;
        }
        case SocialIconKind::Sparkle: {
            QPainterPath star;
            star.moveTo(12 * u, 3.2 * u);
            star.quadTo(12 * u, 12 * u, 20.8 * u, 12 * u);
            star.quadTo(12 * u, 12 * u, 12 * u, 20.8 * u);
            star.quadTo(12 * u, 12 * u, 3.2 * u, 12 * u);
            star.quadTo(12 * u, 12 * u, 12 * u, 3.2 * u);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPath(star);
            break;
        }
        case SocialIconKind::Profile: {
            p.drawEllipse(QPointF(12 * u, 8.4 * u), 3.6 * u, 3.6 * u);
            QPainterPath sh;
            sh.moveTo(5.2 * u, 19.4 * u);
            sh.cubicTo(5.2 * u, 14.5 * u, 18.8 * u, 14.5 * u, 18.8 * u, 19.4 * u);
            p.drawPath(sh);
            break;
        }
        case SocialIconKind::Close: {
            p.drawLine(QPointF(6.5 * u, 6.5 * u), QPointF(17.5 * u, 17.5 * u));
            p.drawLine(QPointF(17.5 * u, 6.5 * u), QPointF(6.5 * u, 17.5 * u));
            break;
        }
        case SocialIconKind::Bolt: {
            QPainterPath bolt;
            bolt.moveTo(13.4 * u, 3.0 * u);
            bolt.lineTo(6.2 * u, 13.0 * u);
            bolt.lineTo(11.6 * u, 13.0 * u);
            bolt.lineTo(10.4 * u, 21.0 * u);
            bolt.lineTo(17.8 * u, 11.0 * u);
            bolt.lineTo(12.4 * u, 11.0 * u);
            bolt.closeSubpath();
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPath(bolt);
            break;
        }
        case SocialIconKind::HeartFilled: {
            QPainterPath heart;
            heart.moveTo(12 * u, 20.0 * u);
            heart.cubicTo(3.5 * u, 14.2 * u, 3.8 * u, 6.4 * u, 8.4 * u, 5.4 * u);
            heart.cubicTo(10.6 * u, 5.0 * u, 11.8 * u, 6.6 * u, 12 * u, 7.8 * u);
            heart.cubicTo(12.2 * u, 6.6 * u, 13.4 * u, 5.0 * u, 15.6 * u, 5.4 * u);
            heart.cubicTo(20.2 * u, 6.4 * u, 20.5 * u, 14.2 * u, 12 * u, 20.0 * u);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPath(heart);
            break;
        }
        case SocialIconKind::Check: {
            QPainterPath ck;
            ck.moveTo(5.2 * u, 12.6 * u);
            ck.lineTo(10.0 * u, 17.4 * u);
            ck.lineTo(19.0 * u, 7.2 * u);
            p.drawPath(ck);
            break;
        }
        case SocialIconKind::Plus: {
            p.drawLine(QPointF(12 * u, 5.5 * u), QPointF(12 * u, 18.5 * u));
            p.drawLine(QPointF(5.5 * u, 12 * u), QPointF(18.5 * u, 12 * u));
            break;
        }
    }

    p.end();
    pm.setDevicePixelRatio(2.0);
    return pm;
}

// ---------------------------------------------------------------------------
// 1. SocialHeroHeader
// ---------------------------------------------------------------------------
SocialHeroHeader::SocialHeroHeader(QWidget* parent) : QWidget(parent) {
    setFixedHeight(78);
    ThemeManager::instance().markDarkScope(this);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(22, 12, 18, 12);
    row->setSpacing(12);

    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(4);

    auto* titleRow = new QHBoxLayout();
    titleRow->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("旅友广场"), this);
    title->setStyleSheet(QStringLiteral(
        "color:#FFFFFF; font-size:20px; font-weight:800; letter-spacing:0.4px;"
        "background:transparent; border:none;"));

    serverPill_ = new QLabel(QStringLiteral("● 正在连接节点..."), this);
    serverPill_->setStyleSheet(QStringLiteral(
        "background:rgba(16,185,129,0.20); color:#6EE7B7; border:1px solid rgba(110,231,183,0.42);"
        "border-radius:11px; padding:2px 10px; font-size:11px; font-weight:700;"));

    statsPill_ = new QLabel(QStringLiteral("发现同行旅友"), this);
    statsPill_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.12); color:rgba(241,245,249,0.95);"
        "border:1px solid rgba(255,255,255,0.18); border-radius:11px;"
        "padding:2px 10px; font-size:11px; font-weight:600;"));

    titleRow->addWidget(title);
    titleRow->addWidget(serverPill_);
    titleRow->addWidget(statsPill_);
    titleRow->addStretch(1);

    subtitleLabel_ = new QLabel(
        QStringLiteral("探索志同道合的旅行伙伴 · 一键关注、浏览游记主页与实时私信互动"), this);
    subtitleLabel_->setStyleSheet(QStringLiteral(
        "color:rgba(226,238,252,0.86); font-size:12px; background:transparent; border:none;"));

    leftCol->addLayout(titleRow);
    leftCol->addWidget(subtitleLabel_);
    row->addLayout(leftCol, 1);

    auto makeGlassBtn = [this](SocialIconKind iconKind, const QString& text) {
        auto* b = new QPushButton(text, this);
        b->setIcon(QIcon(makeSocialIconPixmap(iconKind, 15, QColor("#FFFFFF"))));
        b->setIconSize(QSize(15, 15));
        b->setCursor(Qt::PointingHandCursor);
        b->setFixedHeight(34);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background:rgba(255,255,255,0.13); color:#FFFFFF;"
            "border:1px solid rgba(255,255,255,0.24); border-radius:10px;"
            "padding:0px 13px; font-size:12px; font-weight:700; }"
            "QPushButton:hover { background:rgba(255,255,255,0.23); border-color:rgba(255,255,255,0.42); }"
            "QPushButton:pressed { background:rgba(255,255,255,0.18); }"));
        return b;
    };

    switchBtn_ = makeGlassBtn(SocialIconKind::Server, QStringLiteral("切换节点"));
    connect(switchBtn_, &QPushButton::clicked, this, &SocialHeroHeader::switchServerClicked);

    webBtn_ = makeGlassBtn(SocialIconKind::Globe, QStringLiteral("Web 社区"));
    connect(webBtn_, &QPushButton::clicked, this, &SocialHeroHeader::openWebClicked);

    refreshBtn_ = new QPushButton(QStringLiteral("刷新"), this);
    refreshBtn_->setIconSize(QSize(15, 15));
    refreshBtn_->setCursor(Qt::PointingHandCursor);
    refreshBtn_->setFixedHeight(34);
    applyRefreshButtonTheme();
    connect(refreshBtn_, &QPushButton::clicked, this, &SocialHeroHeader::refreshClicked);

    row->addWidget(switchBtn_);
    row->addWidget(webBtn_);
    row->addWidget(refreshBtn_);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() {
        applyRefreshButtonTheme();
        update();
    });
}

void SocialHeroHeader::applyRefreshButtonTheme() {
    if (!refreshBtn_) return;
    if (ThemeManager::instance().isDark()) {
        refreshBtn_->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Refresh, 15, QColor("#E0F2FE"))));
        refreshBtn_->setStyleSheet(QStringLiteral(
            "QPushButton { background:rgba(59,130,246,0.28); color:#F0F9FF; "
            "border:1px solid rgba(147,197,253,0.45); border-radius:10px; "
            "padding:0px 14px; font-size:12px; font-weight:800; }"
            "QPushButton:hover { background:rgba(59,130,246,0.42); border-color:rgba(191,219,254,0.65); }"
            "QPushButton:pressed { background:rgba(37,99,235,0.45); }"));
    } else {
        refreshBtn_->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Refresh, 15, QColor("#1E3A8A"))));
        refreshBtn_->setStyleSheet(QStringLiteral(
            "QPushButton { background:#FFFFFF; color:#1E3A8A; border:none; border-radius:10px;"
            "padding:0px 14px; font-size:12px; font-weight:800; }"
            "QPushButton:hover { background:#EFF6FF; }"
            "QPushButton:pressed { background:#DBEAFE; }"));
    }
}

void SocialHeroHeader::setServerStatus(bool online, const QString& pillText,
                                       const QString& detailTooltip,
                                       const QString& subtitleText) {
    online_ = online;
    serverPill_->setText(pillText);
    serverPill_->setToolTip(detailTooltip);
    switchBtn_->setToolTip(detailTooltip);
    if (online) {
        serverPill_->setStyleSheet(QStringLiteral(
            "background:rgba(16,185,129,0.22); color:#6EE7B7; border:1px solid rgba(110,231,183,0.44);"
            "border-radius:11px; padding:2px 10px; font-size:11px; font-weight:700;"));
    } else {
        serverPill_->setStyleSheet(QStringLiteral(
            "background:rgba(245,158,11,0.22); color:#FDE68A; border:1px solid rgba(252,211,77,0.44);"
            "border-radius:11px; padding:2px 10px; font-size:11px; font-weight:700;"));
    }
    if (!subtitleText.isEmpty()) {
        subtitleLabel_->setText(subtitleText);
    }
    update();
}

void SocialHeroHeader::setCommunityStats(int totalUsers, int followingCount, int unreadCount) {
    QString text = QStringLiteral("%1 位旅友 · 已关注 %2").arg(totalUsers).arg(followingCount);
    if (unreadCount > 0) {
        text += QStringLiteral(" · %1 条未读").arg(unreadCount);
    }
    statsPill_->setText(text);
}

void SocialHeroHeader::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

    QPainterPath clip;
    clip.addRoundedRect(r, 16, 16);
    p.setClipPath(clip);

    QLinearGradient bg(r.topLeft(), r.bottomRight());
    if (dark) {
        bg.setColorAt(0.0, QColor("#0B132B"));
        bg.setColorAt(0.52, QColor("#172554"));
        bg.setColorAt(1.0, QColor("#0C4A6E"));
    } else {
        bg.setColorAt(0.0, QColor("#0F172A"));
        bg.setColorAt(0.48, QColor("#1D4ED8"));
        bg.setColorAt(1.0, QColor("#0284C7"));
    }
    p.fillRect(r, bg);

    // 右侧柔和极光光晕
    QRadialGradient glow1(r.width() * 0.78, r.height() * 0.12, r.width() * 0.36);
    glow1.setColorAt(0.0, QColor(56, 189, 248, 86));
    glow1.setColorAt(1.0, QColor(56, 189, 248, 0));
    p.fillRect(r, glow1);

    QRadialGradient glow2(r.width() * 0.55, r.height() * 1.1, r.width() * 0.28);
    glow2.setColorAt(0.0, QColor(129, 140, 248, 60));
    glow2.setColorAt(1.0, QColor(129, 140, 248, 0));
    p.fillRect(r, glow2);

    // 艺术星轨与旅友节点连线（象征多端社交网络）
    const QPointF n1(r.width() * 0.54, r.height() * 0.72);
    const QPointF n2(r.width() * 0.63, r.height() * 0.28);
    const QPointF n3(r.width() * 0.72, r.height() * 0.62);
    const QPointF n4(r.width() * 0.83, r.height() * 0.24);
    const QPointF n5(r.width() * 0.91, r.height() * 0.74);

    QPen arcPen(QColor(255, 255, 255, 42), 1.2, Qt::DashLine);
    arcPen.setDashPattern({4, 4});
    p.setPen(arcPen);
    p.setBrush(Qt::NoBrush);
    QPainterPath net;
    net.moveTo(n1);
    net.quadTo(QPointF((n1.x() + n2.x()) * 0.5, r.height() * 0.18), n2);
    net.quadTo(QPointF((n2.x() + n3.x()) * 0.5, r.height() * 0.76), n3);
    net.quadTo(QPointF((n3.x() + n4.x()) * 0.5, r.height() * 0.14), n4);
    net.quadTo(QPointF((n4.x() + n5.x()) * 0.5, r.height() * 0.66), n5);
    p.drawPath(net);

    p.setPen(Qt::NoPen);
    const QPointF nodes[] = {n1, n2, n3, n4, n5};
    for (int i = 0; i < 5; ++i) {
        p.setBrush(QColor(186, 230, 253, 55));
        p.drawEllipse(nodes[i], 6.5, 6.5);
        p.setBrush(QColor(255, 255, 255, i % 2 == 0 ? 190 : 140));
        p.drawEllipse(nodes[i], 2.6, 2.6);
    }

    // 精致内描边
    p.setClipping(false);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, dark ? 24 : 36), 1.0));
    p.drawRoundedRect(r, 16, 16);
}

// ---------------------------------------------------------------------------
// 2. SocialSegmentBar
// ---------------------------------------------------------------------------
SocialSegmentBar::SocialSegmentBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(42);
    setMinimumWidth(332);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);

    slideAnim_ = new QVariantAnimation(this);
    slideAnim_->setDuration(motion::kFast);
    slideAnim_->setEasingCurve(motion::easeOut());
    connect(slideAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        slidePos_ = v.toReal();
        update();
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

QSize SocialSegmentBar::sizeHint() const {
    return QSize(348, 42);
}

void SocialSegmentBar::setCurrentIndex(int index, bool animate) {
    index = std::clamp(index, 0, 1);
    const bool changed = (index != currentIndex_);
    currentIndex_ = index;
    if (animate && motion::enabled() && isVisible()) {
        slideAnim_->stop();
        slideAnim_->setStartValue(slidePos_);
        slideAnim_->setEndValue(static_cast<qreal>(index));
        slideAnim_->start();
    } else {
        slideAnim_->stop();
        slidePos_ = static_cast<qreal>(index);
        update();
    }
    if (changed) emit currentChanged(index);
}

void SocialSegmentBar::setDiscoverCount(int count) {
    if (discoverCount_ == count) return;
    discoverCount_ = std::max(0, count);
    update();
}

void SocialSegmentBar::setUnreadCount(int count) {
    if (unreadCount_ == count) return;
    unreadCount_ = std::max(0, count);
    update();
}

QRectF SocialSegmentBar::tabRect(int idx) const {
    const qreal pad = 4.0;
    const qreal w = (width() - pad * 2.0) / 2.0;
    return QRectF(pad + idx * w, pad, w, height() - pad * 2.0);
}

void SocialSegmentBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

    // 底部圆角轨道
    p.setBrush(dark ? QColor("#0F172A") : QColor("#E2E8F0"));
    p.setPen(QPen(dark ? QColor("#1E293B") : QColor("#CBD5E1"), 1.0));
    p.drawRoundedRect(r, 13, 13);

    // 滑动高亮胶囊
    const qreal pad = 4.0;
    const qreal segW = (width() - pad * 2.0) / 2.0;
    const QRectF pillRect(pad + slidePos_ * segW, pad, segW, height() - pad * 2.0);
    if (dark) {
        QLinearGradient pg(pillRect.topLeft(), pillRect.bottomRight());
        pg.setColorAt(0.0, QColor("#2563EB"));
        pg.setColorAt(1.0, QColor("#1D4ED8"));
        p.setBrush(pg);
        p.setPen(QPen(QColor(96, 165, 250, 90), 1.0));
    } else {
        p.setBrush(QColor("#FFFFFF"));
        p.setPen(QPen(QColor("#DBEAFE"), 1.0));
    }
    p.drawRoundedRect(pillRect, 10, 10);

    const QString labels[2] = {QStringLiteral("发现旅友"), QStringLiteral("消息私信")};
    const SocialIconKind icons[2] = {SocialIconKind::Discover, SocialIconKind::Message};

    QFont f = font();
    f.setPixelSize(13);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);

    for (int i = 0; i < 2; ++i) {
        const QRectF tr = tabRect(i);
        const bool active = (i == currentIndex_);
        const bool hovered = (i == hoverIndex_ && !active);
        QColor fg;
        if (active) {
            fg = dark ? QColor("#FFFFFF") : QColor("#1D4ED8");
        } else if (hovered) {
            fg = dark ? QColor("#E2E8F0") : QColor("#0F172A");
        } else {
            fg = dark ? QColor("#94A3B8") : QColor("#475569");
        }

        const QString badgeText =
            (i == 0 && discoverCount_ > 0)
                ? QString::number(discoverCount_)
                : (i == 1 && unreadCount_ > 0)
                      ? (unreadCount_ > 99 ? QStringLiteral("99+") : QString::number(unreadCount_))
                      : QString();

        const QFontMetrics fm(f);
        const int textW = fm.horizontalAdvance(labels[i]);
        const int iconS = 16;
        int badgeW = 0;
        if (!badgeText.isEmpty()) {
            QFont bf = f;
            bf.setPixelSize(10);
            bf.setBold(true);
            badgeW = std::max(18, QFontMetrics(bf).horizontalAdvance(badgeText) + 10);
        }
        const int totalW = iconS + 6 + textW + (badgeW > 0 ? 6 + badgeW : 0);
        qreal x = tr.center().x() - totalW * 0.5;
        const qreal cy = tr.center().y();

        const QPixmap ico = makeSocialIconPixmap(icons[i], iconS, fg);
        p.drawPixmap(QPointF(x, cy - iconS * 0.5), ico);
        x += iconS + 6;

        p.setPen(fg);
        p.drawText(QRectF(x, tr.top(), textW + 2, tr.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   labels[i]);
        x += textW + 6;

        if (!badgeText.isEmpty()) {
            QRectF br(x, cy - 9.0, badgeW, 18.0);
            p.setPen(Qt::NoPen);
            if (i == 1 && unreadCount_ > 0) {
                p.setBrush(QColor("#EF4444"));
                p.drawRoundedRect(br, 9, 9);
                p.setPen(Qt::white);
            } else {
                p.setBrush(active ? (dark ? QColor(255, 255, 255, 42) : QColor("#DBEAFE"))
                                  : (dark ? QColor("#1E293B") : QColor("#CBD5E1")));
                p.drawRoundedRect(br, 9, 9);
                p.setPen(active ? (dark ? Qt::white : QColor("#1D4ED8"))
                                : (dark ? QColor("#94A3B8") : QColor("#475569")));
            }
            QFont bf = f;
            bf.setPixelSize(10);
            bf.setBold(true);
            p.setFont(bf);
            p.drawText(br, Qt::AlignCenter, badgeText);
            p.setFont(f);
        }
    }
}

void SocialSegmentBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const int idx = (event->position().x() < width() * 0.5) ? 0 : 1;
        setCurrentIndex(idx, true);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void SocialSegmentBar::mouseMoveEvent(QMouseEvent* event) {
    const int idx = (event->position().x() < width() * 0.5) ? 0 : 1;
    if (idx != hoverIndex_) {
        hoverIndex_ = idx;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void SocialSegmentBar::leaveEvent(QEvent* event) {
    hoverIndex_ = -1;
    update();
    QWidget::leaveEvent(event);
}

// ---------------------------------------------------------------------------
// 3. FollowPillButton
// ---------------------------------------------------------------------------
FollowPillButton::FollowPillButton(QWidget* parent) : QAbstractButton(parent) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    hoverAnim_ = new QVariantAnimation(this);
    hoverAnim_->setDuration(motion::kFast);
    hoverAnim_->setEasingCurve(motion::easeOut());
    connect(hoverAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        hoverP_ = v.toReal();
        update();
    });

    burstAnim_ = new QVariantAnimation(this);
    burstAnim_->setDuration(motion::kSlow);
    burstAnim_->setEasingCurve(motion::easeOut());
    connect(burstAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        burstP_ = v.toReal();
        update();
    });
    connect(burstAnim_, &QVariantAnimation::finished, this, [this]() {
        burstP_ = 0.0;
        update();
    });

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void FollowPillButton::setState(State state, bool animate) {
    const bool becameFollowing = (state == State::Following && state_ != State::Following);
    state_ = state;
    updateGeometry();
    update();
    if (animate && becameFollowing) {
        triggerBurst();
    }
}

void FollowPillButton::setCompact(bool compact) {
    compact_ = compact;
    updateGeometry();
    update();
}

QSize FollowPillButton::sizeHint() const {
    if (compact_) {
        return QSize(state_ == State::Self ? 78 : 84, 28);
    }
    return QSize(state_ == State::Self ? 88 : 94, 32);
}

void FollowPillButton::animateHover(qreal target) {
    if (!motion::enabled()) {
        hoverAnim_->stop();
        hoverP_ = target;
        update();
        return;
    }
    hoverAnim_->stop();
    hoverAnim_->setStartValue(hoverP_);
    hoverAnim_->setEndValue(target);
    hoverAnim_->start();
}

void FollowPillButton::triggerBurst() {
    if (!motion::enabled()) return;
    burstAnim_->stop();
    burstAnim_->setStartValue(0.01);
    burstAnim_->setEndValue(1.0);
    burstAnim_->start();
}

void FollowPillButton::enterEvent(QEnterEvent* event) {
    hovered_ = true;
    animateHover(1.0);
    QAbstractButton::enterEvent(event);
}

void FollowPillButton::leaveEvent(QEvent* event) {
    hovered_ = false;
    pressed_ = false;
    animateHover(0.0);
    QAbstractButton::leaveEvent(event);
}

void FollowPillButton::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pressed_ = true;
        update();
    }
    QAbstractButton::mousePressEvent(event);
}

void FollowPillButton::mouseReleaseEvent(QMouseEvent* event) {
    pressed_ = false;
    update();
    QAbstractButton::mouseReleaseEvent(event);
}

void FollowPillButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    if (pressed_) {
        r.adjust(0.8, 0.8, -0.8, -0.8);
    }
    const qreal rad = r.height() * 0.5;

    QString label;
    QColor fg;
    SocialIconKind icoKind = SocialIconKind::Plus;
    bool drawIcon = true;

    if (state_ == State::Self) {
        label = QStringLiteral("我的主页");
        drawIcon = false;
        const QColor bg = mixColor(dark ? QColor("#1E293B") : QColor("#F1F5F9"),
                                   dark ? QColor("#334155") : QColor("#E2E8F0"), hoverP_);
        p.setBrush(bg);
        p.setPen(QPen(dark ? QColor("#334155") : QColor("#CBD5E1"), 1.0));
        p.drawRoundedRect(r, rad, rad);
        fg = dark ? QColor("#CBD5E1") : QColor("#475569");
    } else if (state_ == State::Following) {
        // 悬停时平滑过渡到淡玫红「取消关注」，符合小红书/微博/B站习惯
        const bool showUnfollow = hovered_;
        label = showUnfollow ? QStringLiteral("取消关注") : QStringLiteral("已关注");
        drawIcon = !showUnfollow;
        icoKind = SocialIconKind::Check;

        const QColor bgIdle = dark ? QColor(16, 185, 129, 34) : QColor("#ECFDF5");
        const QColor bgHover = dark ? QColor(244, 63, 94, 42) : QColor("#FFF1F2");
        const QColor bdIdle = dark ? QColor(52, 211, 153, 100) : QColor("#A7F3D0");
        const QColor bdHover = dark ? QColor(251, 113, 133, 130) : QColor("#FECDD3");

        p.setBrush(mixColor(bgIdle, bgHover, hoverP_));
        p.setPen(QPen(mixColor(bdIdle, bdHover, hoverP_), 1.0));
        p.drawRoundedRect(r, rad, rad);

        fg = mixColor(dark ? QColor("#34D399") : QColor("#047857"),
                      dark ? QColor("#FB7185") : QColor("#E11D48"), hoverP_);
    } else {
        label = QStringLiteral("关注");
        icoKind = SocialIconKind::Plus;
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0.0, mixColor(QColor("#2563EB"), QColor("#1D4ED8"), hoverP_));
        g.setColorAt(1.0, mixColor(QColor("#3B82F6"), QColor("#2563EB"), hoverP_));
        p.setBrush(g);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(r, rad, rad);
        fg = Qt::white;
    }

    // 点击关注时的星环微动效
    if (burstP_ > 0.0 && burstP_ < 1.0) {
        const qreal alpha = (1.0 - burstP_) * 180.0;
        QColor ringColor(16, 185, 129, static_cast<int>(alpha));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ringColor, 1.8 * (1.0 - burstP_)));
        const qreal expand = burstP_ * 5.0;
        p.drawRoundedRect(r.adjusted(-expand, -expand * 0.6, expand, expand * 0.6),
                          rad + expand * 0.6, rad + expand * 0.6);
    }

    QFont f = font();
    f.setPixelSize(compact_ ? 11 : 12);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(fg);

    const QFontMetrics fm(f);
    const int textW = fm.horizontalAdvance(label);
    const int icoS = compact_ ? 12 : 13;
    if (drawIcon) {
        const int totalW = icoS + 4 + textW;
        const qreal x = r.center().x() - totalW * 0.5;
        const QPixmap pm = makeSocialIconPixmap(icoKind, icoS, fg);
        p.drawPixmap(QPointF(x, r.center().y() - icoS * 0.5), pm);
        p.drawText(QRectF(x + icoS + 4, r.top(), textW + 2, r.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, label);
    } else {
        p.drawText(r, Qt::AlignCenter, label);
    }
}

// ---------------------------------------------------------------------------
// 4. TravelerCardWidget
// ---------------------------------------------------------------------------
TravelerCardWidget::TravelerCardWidget(const travel::net::CommunityUserItem& user,
                                       const QPixmap& avatar,
                                       const QStringList& sharedInterests,
                                       bool selected,
                                       QWidget* parent)
    : QFrame(parent), user_(user), selected_(selected), hasShared_(!sharedInterests.isEmpty()) {
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(148);
    setMaximumHeight(164);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    hoverAnim_ = new QVariantAnimation(this);
    hoverAnim_->setDuration(motion::kFast);
    hoverAnim_->setEasingCurve(motion::easeOut());
    connect(hoverAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        hoverP_ = v.toReal();
        update();
    });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(15, 13, 15, 12);
    root->setSpacing(9);

    // 顶行：头像 + 昵称/角色徽章 + 一键关注按钮
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(11);

    auto* avatarBox = new QWidget(this);
    avatarBox->setFixedSize(48, 48);
    auto* avatarLbl = new QLabel(avatarBox);
    avatarLbl->setGeometry(0, 0, 46, 46);
    avatarLbl->setPixmap(avatar);
    avatarLbl->setScaledContents(false);

    // 在线活跃绿点（24 小时内登录）
    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const bool recentActive = (user.lastLoginAt > 0 && (nowSec - user.lastLoginAt) < 86400);
    if (recentActive) {
        auto* dot = new QLabel(avatarBox);
        dot->setFixedSize(13, 13);
        dot->move(34, 34);
        ThemeManager::instance().setSheet(
            dot, QStringLiteral("QLabel { background:#10B981; border:2px solid #FFFFFF; border-radius:6px; }"));
        dot->setToolTip(QStringLiteral("近期活跃"));
    }

    auto* nameCol = new QVBoxLayout();
    nameCol->setSpacing(3);

    auto* nameLine = new QHBoxLayout();
    nameLine->setSpacing(6);
    auto* nameLbl = new ElidedLabel(user.name, this);
    ThemeManager::instance().setSheet(
        nameLbl, QStringLiteral("QLabel { color:#0F172A; font-size:14.5px; font-weight:800; "
                                "background:transparent; border:none; }"));
    nameLine->addWidget(nameLbl, 1);

    auto makeBadge = [this](const QString& text, const QString& bgHex, const QString& fgHex) {
        auto* b = new QLabel(text, this);
        b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        ThemeManager::instance().setSheet(
            b, QStringLiteral("QLabel { background:%1; color:%2; border-radius:8px; "
                              "padding:1px 7px; font-size:10.5px; font-weight:700; }")
                   .arg(bgHex, fgHex));
        return b;
    };

    if (user.isMe) {
        nameLine->addWidget(makeBadge(QStringLiteral("我"), QStringLiteral("#DBEAFE"),
                                      QStringLiteral("#1D4ED8")));
    } else if (user.role == QLatin1String("admin")) {
        nameLine->addWidget(makeBadge(QStringLiteral("管理员"), QStringLiteral("#F3E8FF"),
                                      QStringLiteral("#7C3AED")));
    }
    if (user.status == QLatin1String("muted")) {
        nameLine->addWidget(makeBadge(QStringLiteral("禁言中"), QStringLiteral("#FEF3C7"),
                                      QStringLiteral("#B45309")));
    }

    QString subMeta = QStringLiteral("UID #%1").arg(user.uid);
    if (!sharedInterests.isEmpty() && !user.isMe) {
        subMeta += QStringLiteral(" · %1 项共同兴趣").arg(sharedInterests.size());
    } else if (user.lastLoginAt > 0) {
        subMeta += QStringLiteral(" · %1活跃").arg(formatRelativeSocialTime(user.lastLoginAt));
    }
    auto* subLbl = new ElidedLabel(subMeta, this);
    ThemeManager::instance().setSheet(
        subLbl, QStringLiteral("QLabel { color:%1; font-size:11.5px; font-weight:%2; "
                               "background:transparent; border:none; }")
                    .arg(!sharedInterests.isEmpty() && !user.isMe ? QStringLiteral("#059669")
                                                                  : QStringLiteral("#64748B"),
                         !sharedInterests.isEmpty() && !user.isMe ? QStringLiteral("600")
                                                                  : QStringLiteral("500")));

    nameCol->addLayout(nameLine);
    nameCol->addWidget(subLbl);

    followBtn_ = new FollowPillButton(this);
    followBtn_->setCompact(true);
    followBtn_->setState(user.isMe ? FollowPillButton::State::Self
                                   : (user.isFollowing ? FollowPillButton::State::Following
                                                       : FollowPillButton::State::NotFollowing),
                         false);
    connect(followBtn_, &QAbstractButton::clicked, this, [this]() {
        if (user_.isMe) {
            emit cardClicked(user_.uid);
        } else {
            emit followClicked(user_.uid);
        }
    });

    topRow->addWidget(avatarBox);
    topRow->addLayout(nameCol, 1);
    topRow->addWidget(followBtn_, 0, Qt::AlignTop);
    root->addLayout(topRow);

    // 中行：兴趣标签胶囊
    auto* tagsRow = new QHBoxLayout();
    tagsRow->setSpacing(6);
    if (user.interests.isEmpty()) {
        auto* emptyTag = new ElidedLabel(QStringLiteral("热爱探索远方，暂未设置旅行标签"), this);
        ThemeManager::instance().setSheet(
            emptyTag, QStringLiteral("QLabel { color:#94A3B8; font-size:11.5px; font-style:italic; "
                                     "background:transparent; border:none; }"));
        tagsRow->addWidget(emptyTag, 1);
    } else {
        const int maxShow = std::min<int>(user.interests.size(), 4);
        for (int i = 0; i < maxShow; ++i) {
            const QString tag = user.interests[i].trimmed();
            if (tag.isEmpty()) continue;
            const bool shared = sharedInterests.contains(tag);
            auto* chip = new QLabel(QStringLiteral("# %1").arg(tag), this);
            chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            ThemeManager::instance().setSheet(
                chip,
                shared
                    ? QStringLiteral(
                          "QLabel { background:#ECFDF5; color:#047857; border:1px solid #A7F3D0; "
                          "border-radius:9px; padding:2px 8px; font-size:11px; font-weight:700; }")
                    : QStringLiteral(
                          "QLabel { background:#F1F5F9; color:#475569; border:1px solid #E2E8F0; "
                          "border-radius:9px; padding:2px 8px; font-size:11px; font-weight:600; }"));
            tagsRow->addWidget(chip);
        }
        if (user.interests.size() > maxShow) {
            auto* more = new QLabel(QStringLiteral("+%1").arg(user.interests.size() - maxShow), this);
            ThemeManager::instance().setSheet(
                more, QStringLiteral("QLabel { color:#64748B; font-size:11px; font-weight:700; "
                                     "background:transparent; border:none; }"));
            tagsRow->addWidget(more);
        }
        tagsRow->addStretch(1);
    }
    root->addLayout(tagsRow);

    // 底行：社交数据统计 + 一键私信按钮
    auto* botRow = new QHBoxLayout();
    botRow->setSpacing(8);

    statsLabel_ = new QLabel(
        QStringLiteral("粉丝 %1 · 关注 %2 · 游记 %3 · 评论 %4")
            .arg(user.followerCount)
            .arg(user.followingCount)
            .arg(user.diaryCount)
            .arg(user.commentCount),
        this);
    ThemeManager::instance().setSheet(
        statsLabel_, QStringLiteral("QLabel { color:#64748B; font-size:11.5px; font-weight:500; "
                                    "background:transparent; border:none; }"));
    botRow->addWidget(statsLabel_, 1);

    if (!user.isMe) {
        auto* chatBtn = new QPushButton(QStringLiteral("私信"), this);
        chatBtn->setCursor(Qt::PointingHandCursor);
        chatBtn->setFixedHeight(26);
        chatBtn->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::ChatBubble, 13, QColor("#2563EB"))));
        chatBtn->setIconSize(QSize(13, 13));
        ThemeManager::instance().setSheet(
            chatBtn, QStringLiteral(
                         "QPushButton { background:#EFF6FF; color:#1D4ED8; "
                         "border:1px solid #BFDBFE; border-radius:13px; "
                         "min-height:24px; max-height:26px; padding:0px 11px; "
                         "font-size:11.5px; font-weight:700; }"
                         "QPushButton:hover { background:#DBEAFE; border-color:#60A5FA; }"
                         "QPushButton:pressed { background:#BFDBFE; }"));
        connect(chatBtn, &QPushButton::clicked, this, [this]() { emit chatClicked(user_.uid); });
        botRow->addWidget(chatBtn);
    } else {
        auto* hint = new QLabel(QStringLiteral("点击预览主页 →"), this);
        ThemeManager::instance().setSheet(
            hint, QStringLiteral("QLabel { color:#3B82F6; font-size:11.5px; font-weight:600; "
                                 "background:transparent; border:none; }"));
        botRow->addWidget(hint);
    }

    root->addLayout(botRow);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void TravelerCardWidget::setSelected(bool selected) {
    if (selected_ == selected) return;
    selected_ = selected;
    update();
}

void TravelerCardWidget::setFollowing(bool following, int followerCount, bool animate) {
    user_.isFollowing = following;
    if (followerCount >= 0) user_.followerCount = followerCount;
    if (followBtn_ && !user_.isMe) {
        followBtn_->setState(following ? FollowPillButton::State::Following
                                       : FollowPillButton::State::NotFollowing,
                             animate);
    }
    if (statsLabel_) {
        statsLabel_->setText(QStringLiteral("粉丝 %1 · 关注 %2 · 游记 %3 · 评论 %4")
                                 .arg(user_.followerCount)
                                 .arg(user_.followingCount)
                                 .arg(user_.diaryCount)
                                 .arg(user_.commentCount));
    }
}

void TravelerCardWidget::animateHover(qreal target) {
    if (!motion::enabled()) {
        hoverAnim_->stop();
        hoverP_ = target;
        update();
        return;
    }
    hoverAnim_->stop();
    hoverAnim_->setStartValue(hoverP_);
    hoverAnim_->setEndValue(target);
    hoverAnim_->start();
}

void TravelerCardWidget::enterEvent(QEnterEvent* event) {
    animateHover(1.0);
    QFrame::enterEvent(event);
}

void TravelerCardWidget::leaveEvent(QEvent* event) {
    animateHover(0.0);
    QFrame::leaveEvent(event);
}

void TravelerCardWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit cardClicked(user_.uid);
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void TravelerCardWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);

    const QColor baseBg = dark ? QColor("#111C31") : QColor("#FFFFFF");
    const QColor hoverBg = dark ? QColor("#16233D") : QColor("#F8FAFC");
    const QColor selBg = dark ? QColor("#172554") : QColor("#F0F7FF");

    QColor bg = selected_ ? selBg : mixColor(baseBg, hoverBg, hoverP_);
    QColor border = selected_
                        ? (dark ? QColor("#60A5FA") : QColor("#2563EB"))
                        : mixColor(dark ? QColor("#1E293B") : QColor("#E2E8F0"),
                                   dark ? QColor("#3B82F6") : QColor("#93C5FD"), hoverP_);

    p.setBrush(bg);
    p.setPen(QPen(border, selected_ ? 1.6 : 1.0));
    p.drawRoundedRect(r, 14, 14);

    // 选中或共同兴趣时的顶部柔光饰条
    if (selected_ || hasShared_) {
        QPainterPath clip;
        clip.addRoundedRect(r, 14, 14);
        p.setClipPath(clip);
        QLinearGradient bar(r.left(), r.top(), r.right(), r.top());
        if (selected_) {
            bar.setColorAt(0.0, QColor("#2563EB"));
            bar.setColorAt(1.0, QColor("#38BDF8"));
        } else {
            bar.setColorAt(0.0, QColor(16, 185, 129, 140));
            bar.setColorAt(1.0, QColor(56, 189, 248, 90));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(bar);
        p.drawRect(QRectF(r.left(), r.top(), r.width(), selected_ ? 3.0 : 2.2));
    }
}

// ---------------------------------------------------------------------------
// 5. TravelerProfilePanel
// ---------------------------------------------------------------------------
TravelerProfilePanel::TravelerProfilePanel(QWidget* parent) : QFrame(parent) {
    setMinimumWidth(310);
    setMaximumWidth(370);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    stateStack_ = new QStackedWidget(this);
    ThemeManager::instance().setSheet(
        stateStack_, QStringLiteral("QStackedWidget { background:transparent; border:none; }"));
    outer->addWidget(stateStack_, 1);

    // Page 0: 空占位引导
    auto* emptyPage = new QWidget(stateStack_);
    ThemeManager::instance().setSheet(emptyPage, QStringLiteral("QWidget { background:transparent; }"));
    auto* emptyLay = new QVBoxLayout(emptyPage);
    emptyLay->setContentsMargins(24, 48, 24, 48);
    emptyLay->setSpacing(10);
    emptyLay->addStretch(1);
    auto* emptyIcon = new QLabel(emptyPage);
    emptyIcon->setAlignment(Qt::AlignCenter);
    emptyIcon->setPixmap(makeSocialIconPixmap(SocialIconKind::Profile, 44, QColor("#94A3B8")));
    auto* emptyTitle = new QLabel(QStringLiteral("点击任意旅友卡片"), emptyPage);
    emptyTitle->setAlignment(Qt::AlignCenter);
    ThemeManager::instance().setSheet(
        emptyTitle, QStringLiteral("QLabel { color:#334155; font-size:14px; font-weight:700; "
                                   "background:transparent; border:none; }"));
    auto* emptyDesc = new QLabel(
        QStringLiteral("在此直接预览 TA 的旅行主页、兴趣标签、游记作品与近期互动，也可一键关注或发私信"),
        emptyPage);
    emptyDesc->setAlignment(Qt::AlignCenter);
    emptyDesc->setWordWrap(true);
    ThemeManager::instance().setSheet(
        emptyDesc, QStringLiteral("QLabel { color:#94A3B8; font-size:12px; line-height:1.5; "
                                  "background:transparent; border:none; }"));
    emptyLay->addWidget(emptyIcon);
    emptyLay->addWidget(emptyTitle);
    emptyLay->addWidget(emptyDesc);
    emptyLay->addStretch(2);
    stateStack_->addWidget(emptyPage);

    // Page 1: 加载态
    auto* loadPage = new QWidget(stateStack_);
    ThemeManager::instance().setSheet(loadPage, QStringLiteral("QWidget { background:transparent; }"));
    auto* loadLay = new QVBoxLayout(loadPage);
    loadingLabel_ = new QLabel(QStringLiteral("正在加载旅友主页..."), loadPage);
    loadingLabel_->setAlignment(Qt::AlignCenter);
    ThemeManager::instance().setSheet(
        loadingLabel_, QStringLiteral("QLabel { color:#64748B; font-size:13px; font-weight:600; "
                                      "background:transparent; border:none; }"));
    loadLay->addWidget(loadingLabel_, 1);
    stateStack_->addWidget(loadPage);

    // Page 2: 真实主页视图
    auto* profilePage = new QWidget(stateStack_);
    ThemeManager::instance().setSheet(profilePage, QStringLiteral("QWidget { background:transparent; }"));
    auto* profRoot = new QVBoxLayout(profilePage);
    profRoot->setContentsMargins(1, 1, 1, 1);
    profRoot->setSpacing(0);

    auto* cover = new ProfileCoverWidget(profilePage);
    coverBanner_ = cover;
    auto* coverLay = new QHBoxLayout(cover);
    coverLay->setContentsMargins(14, 10, 10, 10);
    auto* coverTag = new QLabel(QStringLiteral("旅友名片"), cover);
    coverTag->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.18); color:#FFFFFF; border:1px solid rgba(255,255,255,0.28);"
        "border-radius:10px; padding:2px 9px; font-size:10.5px; font-weight:700;"));
    auto* closeBtn = new QPushButton(cover);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setFixedSize(26, 26);
    closeBtn->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Close, 13, Qt::white)));
    closeBtn->setIconSize(QSize(13, 13));
    closeBtn->setToolTip(QStringLiteral("收起主页抽屉"));
    closeBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(15,23,42,0.34); border:1px solid rgba(255,255,255,0.24); "
        "border-radius:13px; padding:0px; }"
        "QPushButton:hover { background:rgba(15,23,42,0.58); }"));
    connect(closeBtn, &QPushButton::clicked, this, &TravelerProfilePanel::closeRequested);
    coverLay->addWidget(coverTag, 0, Qt::AlignTop);
    coverLay->addStretch(1);
    coverLay->addWidget(closeBtn, 0, Qt::AlignTop);
    profRoot->addWidget(cover);

    // 主页主体（透明底，透出 TravelerProfilePanel 统一圆角卡片表面）
    auto* body = new QWidget(profilePage);
    ThemeManager::instance().setSheet(body, QStringLiteral("QWidget { background:transparent; }"));
    auto* bodyLay = new QVBoxLayout(body);
    bodyLay->setContentsMargins(16, 12, 16, 14);
    bodyLay->setSpacing(12);

    // 头像 + 昵称
    auto* idRow = new QHBoxLayout();
    idRow->setSpacing(12);
    avatarLabel_ = new QLabel(body);
    avatarLabel_->setFixedSize(56, 56);
    auto* idCol = new QVBoxLayout();
    idCol->setSpacing(3);
    nameLabel_ = new ElidedLabel(QString(), body);
    ThemeManager::instance().setSheet(
        nameLabel_, QStringLiteral("QLabel { color:#0F172A; font-size:17px; font-weight:800; "
                                   "background:transparent; border:none; }"));
    metaLabel_ = new QLabel(body);
    ThemeManager::instance().setSheet(
        metaLabel_, QStringLiteral("QLabel { color:#64748B; font-size:11.5px; "
                                   "background:transparent; border:none; }"));
    idCol->addWidget(nameLabel_);
    idCol->addWidget(metaLabel_);
    idRow->addWidget(avatarLabel_);
    idRow->addLayout(idCol, 1);
    bodyLay->addLayout(idRow);

    // 关注 + 发私信 主操作行
    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);
    followBtn_ = new FollowPillButton(body);
    connect(followBtn_, &QAbstractButton::clicked, this, [this]() {
        if (currentUid_ > 0 && !currentIsMe_) {
            emit followToggled(currentUid_, !currentFollowing_);
        }
    });

    chatBtn_ = new QPushButton(QStringLiteral("发私信聊聊"), body);
    chatBtn_->setCursor(Qt::PointingHandCursor);
    chatBtn_->setFixedHeight(32);
    chatBtn_->setIcon(QIcon(makeSocialIconPixmap(SocialIconKind::Message, 14, Qt::white)));
    chatBtn_->setIconSize(QSize(14, 14));
    ThemeManager::instance().setSheet(
        chatBtn_, QStringLiteral(
                      "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
                      "stop:0 #6366F1, stop:1 #2563EB); color:#FFFFFF; border:none; "
                      "border-radius:16px; min-height:30px; max-height:32px; padding:0px 14px; "
                      "font-size:12px; font-weight:700; }"
                      "QPushButton:hover { background:#4F46E5; }"));
    connect(chatBtn_, &QPushButton::clicked, this, [this]() {
        if (currentUid_ > 0 && !currentIsMe_) {
            emit startChatRequested(currentUid_, currentName_);
        }
    });

    actRow->addWidget(followBtn_);
    actRow->addWidget(chatBtn_, 1);
    bodyLay->addLayout(actRow);

    // 3 格社交数据面板
    auto* statsBox = new QFrame(body);
    ThemeManager::instance().setSheet(
        statsBox, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                 "border-radius:12px; }"));
    auto* statsGrid = new QHBoxLayout(statsBox);
    statsGrid->setContentsMargins(8, 10, 8, 10);
    statsGrid->setSpacing(4);
    auto makeStatTile = [&](const QString& title, QLabel** outNum) {
        auto* col = new QVBoxLayout();
        col->setSpacing(2);
        auto* num = new QLabel(QStringLiteral("0"), statsBox);
        num->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            num, QStringLiteral("QLabel { color:#0F172A; font-size:16px; font-weight:800; "
                                "background:transparent; border:none; }"));
        auto* cap = new QLabel(title, statsBox);
        cap->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            cap, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                                "background:transparent; border:none; }"));
        col->addWidget(num);
        col->addWidget(cap);
        *outNum = num;
        return col;
    };
    statsGrid->addLayout(makeStatTile(QStringLiteral("粉丝"), &statFollowers_), 1);
    statsGrid->addLayout(makeStatTile(QStringLiteral("关注"), &statFollowing_), 1);
    statsGrid->addLayout(makeStatTile(QStringLiteral("游记/互动"), &statWorks_), 1);
    bodyLay->addWidget(statsBox);

    // 兴趣标签区（左对齐紧凑胶囊流，视觉上与下方作品切换条清晰区分）
    tagsContainer_ = new QWidget(body);
    ThemeManager::instance().setSheet(
        tagsContainer_, QStringLiteral("QWidget { background:transparent; }"));
    auto* tagsVBox = new QVBoxLayout(tagsContainer_);
    tagsVBox->setContentsMargins(0, 0, 0, 0);
    tagsVBox->setSpacing(6);
    bodyLay->addWidget(tagsContainer_);

    // 子 Tab：统一轨道容器包裹「游记作品 / 互动评论」
    auto* subTabTrack = new QFrame(body);
    ThemeManager::instance().setSheet(
        subTabTrack, QStringLiteral("QFrame { background:#F1F5F9; border:1px solid #E2E8F0; "
                                    "border-radius:11px; }"));
    auto* subTabRow = new QHBoxLayout(subTabTrack);
    subTabRow->setContentsMargins(3, 3, 3, 3);
    subTabRow->setSpacing(4);
    auto makeSubTab = [subTabTrack](const QString& label) {
        auto* b = new QPushButton(label, subTabTrack);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setFixedHeight(28);
        ThemeManager::instance().setSheet(
            b, QStringLiteral(
                   "QPushButton { background:transparent; color:#64748B; border:none; "
                   "border-radius:8px; min-height:26px; max-height:28px; padding:0px 10px; "
                   "font-size:12px; font-weight:700; }"
                   "QPushButton:hover { color:#0F172A; }"
                   "QPushButton:checked { background:#FFFFFF; color:#1D4ED8; "
                   "border:1px solid #DBEAFE; }"));
        return b;
    };
    tabDiariesBtn_ = makeSubTab(QStringLiteral("游记作品 (0)"));
    tabCommentsBtn_ = makeSubTab(QStringLiteral("互动评论 (0)"));
    tabDiariesBtn_->setChecked(true);
    connect(tabDiariesBtn_, &QPushButton::clicked, this, [this]() { switchSubTab(0); });
    connect(tabCommentsBtn_, &QPushButton::clicked, this, [this]() { switchSubTab(1); });
    subTabRow->addWidget(tabDiariesBtn_, 1);
    subTabRow->addWidget(tabCommentsBtn_, 1);
    bodyLay->addWidget(subTabTrack);

    contentStack_ = new QStackedWidget(body);
    ThemeManager::instance().setSheet(
        contentStack_, QStringLiteral("QStackedWidget { background:transparent; border:none; }"));
    auto makeScrollList = [&](QVBoxLayout** outLayout) {
        auto* sa = new QScrollArea(contentStack_);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        ThemeManager::instance().setSheet(
            sa, QStringLiteral("QScrollArea { background:transparent; border:none; }"));
        auto* host = new QWidget(sa);
        host->setAutoFillBackground(false);
        ThemeManager::instance().setSheet(
            host, QStringLiteral("QWidget { background:transparent; }"));
        auto* lay = new QVBoxLayout(host);
        lay->setContentsMargins(0, 2, 4, 2);
        lay->setSpacing(8);
        sa->setWidget(host);
        *outLayout = lay;
        return sa;
    };
    contentStack_->addWidget(makeScrollList(&diariesListLayout_));
    contentStack_->addWidget(makeScrollList(&commentsListLayout_));
    bodyLay->addWidget(contentStack_, 1);

    profRoot->addWidget(body, 1);
    stateStack_->addWidget(profilePage);
    stateStack_->setCurrentIndex(0);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void TravelerProfilePanel::showPlaceholder() {
    currentUid_ = 0;
    stateStack_->setCurrentIndex(0);
}

void TravelerProfilePanel::showLoading(const QString& userName) {
    loadingLabel_->setText(QStringLiteral("正在加载 %1 的公开主页...").arg(userName));
    stateStack_->setCurrentIndex(1);
}

void TravelerProfilePanel::showProfile(const travel::net::CommunityUserProfile& profile,
                                       const QPixmap& avatar,
                                       bool isMe,
                                       const QStringList& sharedInterests) {
    rebuildCoverAndBody(profile, avatar, isMe, sharedInterests);
    stateStack_->setCurrentIndex(2);
}

void TravelerProfilePanel::updateFollowState(bool isFollowing, int followerCount) {
    currentFollowing_ = isFollowing;
    if (followBtn_ && !currentIsMe_) {
        followBtn_->setState(isFollowing ? FollowPillButton::State::Following
                                         : FollowPillButton::State::NotFollowing,
                             true);
    }
    if (statFollowers_ && followerCount >= 0) {
        statFollowers_->setText(QString::number(followerCount));
    }
}

void TravelerProfilePanel::switchSubTab(int idx) {
    activeSubTab_ = idx;
    tabDiariesBtn_->setChecked(idx == 0);
    tabCommentsBtn_->setChecked(idx == 1);
    contentStack_->setCurrentIndex(idx);
}

void TravelerProfilePanel::rebuildCoverAndBody(const travel::net::CommunityUserProfile& p,
                                               const QPixmap& avatar,
                                               bool isMe,
                                               const QStringList& sharedInterests) {
    currentUid_ = p.uid;
    currentName_ = p.name;
    currentFollowing_ = p.isFollowing;
    currentIsMe_ = isMe;

    const auto [cA, cB] = coverPaletteForUid(p.uid);
    if (auto* cw = dynamic_cast<ProfileCoverWidget*>(coverBanner_)) {
        cw->setPaletteColors(cA, cB);
    }

    avatarLabel_->setPixmap(avatar);
    nameLabel_->setFullText(p.name + (isMe ? QStringLiteral("（我）") : QString()));

    QString roleMeta = (p.role == QLatin1String("admin")) ? QStringLiteral("社区管理员")
                                                          : QStringLiteral("旅行探索者");
    if (p.status == QLatin1String("muted")) roleMeta += QStringLiteral(" · 禁言中");
    metaLabel_->setText(QStringLiteral("UID #%1 · %2").arg(p.uid).arg(roleMeta));

    followBtn_->setState(isMe ? FollowPillButton::State::Self
                              : (p.isFollowing ? FollowPillButton::State::Following
                                               : FollowPillButton::State::NotFollowing),
                         false);
    followBtn_->setVisible(!isMe);
    chatBtn_->setVisible(!isMe);

    statFollowers_->setText(QString::number(p.followerCount));
    statFollowing_->setText(QString::number(p.followingCount));
    statWorks_->setText(QString::number(p.diaries.size() + p.comments.size()));

    // 重建兴趣标签云（紧凑左对齐胶囊，最多每行 3 枚，不强行拉满宽）
    if (auto* vbox = qobject_cast<QVBoxLayout*>(tagsContainer_->layout())) {
        clearLayoutItems(vbox);
        auto* caption = new QLabel(QStringLiteral("兴趣标签"), tagsContainer_);
        ThemeManager::instance().setSheet(
            caption, QStringLiteral("QLabel { color:#64748B; font-size:11px; font-weight:700; "
                                    "background:transparent; border:none; }"));
        vbox->addWidget(caption);
        if (p.interests.isEmpty()) {
            auto* none = new QLabel(QStringLiteral("暂未设置旅行兴趣标签"), tagsContainer_);
            ThemeManager::instance().setSheet(
                none, QStringLiteral("QLabel { color:#64748B; font-size:11.5px; font-style:italic; "
                                     "background:transparent; border:none; }"));
            vbox->addWidget(none);
        } else {
            QHBoxLayout* curRow = nullptr;
            int col = 0;
            for (const QString& tag : p.interests) {
                if (!curRow || col >= 3) {
                    if (curRow) curRow->addStretch(1);
                    curRow = new QHBoxLayout();
                    curRow->setContentsMargins(0, 0, 0, 0);
                    curRow->setSpacing(6);
                    vbox->addLayout(curRow);
                    col = 0;
                }
                const bool shared = sharedInterests.contains(tag);
                auto* chip = new QLabel(QStringLiteral("# %1").arg(tag), tagsContainer_);
                chip->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
                ThemeManager::instance().setSheet(
                    chip,
                    shared
                        ? QStringLiteral(
                              "QLabel { background:#ECFDF5; color:#047857; border:1px solid #A7F3D0; "
                              "border-radius:10px; padding:3px 10px; font-size:11px; font-weight:700; }")
                        : QStringLiteral(
                              "QLabel { background:#F1F5F9; color:#334155; border:1px solid #E2E8F0; "
                              "border-radius:10px; padding:3px 10px; font-size:11px; font-weight:600; }"));
                curRow->addWidget(chip);
                ++col;
            }
            if (curRow) curRow->addStretch(1);
        }
    }

    tabDiariesBtn_->setText(QStringLiteral("游记作品 (%1)").arg(p.diaries.size()));
    tabCommentsBtn_->setText(QStringLiteral("互动评论 (%1)").arg(p.comments.size()));

    // 重建游记列表
    clearLayoutItems(diariesListLayout_);
    if (p.diaries.isEmpty()) {
        auto* none = new QLabel(QStringLiteral("TA 还没有发布公开游记"), this);
        none->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            none, QStringLiteral("QLabel { color:#94A3B8; font-size:12px; padding:24px 8px; "
                                 "background:transparent; border:none; }"));
        diariesListLayout_->addWidget(none);
    } else {
        for (const auto& d : p.diaries) {
            auto* card = new QFrame(this);
            ThemeManager::instance().setSheet(
                card, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                     "border-radius:10px; }"));
            auto* cl = new QVBoxLayout(card);
            cl->setContentsMargins(10, 8, 10, 8);
            cl->setSpacing(4);
            auto* tl = new ElidedLabel(d.title, card);
            ThemeManager::instance().setSheet(
                tl, QStringLiteral("QLabel { color:#0F172A; font-size:12.5px; font-weight:700; "
                                   "background:transparent; border:none; }"));
            auto* ml = new QLabel(QStringLiteral("%1 · 热度 %2 · 评分 %3")
                                      .arg(d.destination)
                                      .arg(d.views)
                                      .arg(d.avgRating, 0, 'f', 1),
                                  card);
            ThemeManager::instance().setSheet(
                ml, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                                   "background:transparent; border:none; }"));
            cl->addWidget(tl);
            cl->addWidget(ml);
            diariesListLayout_->addWidget(card);
        }
    }
    diariesListLayout_->addStretch(1);

    // 重建评论列表
    clearLayoutItems(commentsListLayout_);
    if (p.comments.isEmpty()) {
        auto* none = new QLabel(QStringLiteral("TA 还没有发布公开互动评论"), this);
        none->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            none, QStringLiteral("QLabel { color:#94A3B8; font-size:12px; padding:24px 8px; "
                                 "background:transparent; border:none; }"));
        commentsListLayout_->addWidget(none);
    } else {
        for (const auto& c : p.comments) {
            auto* card = new QFrame(this);
            ThemeManager::instance().setSheet(
                card, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                     "border-radius:10px; }"));
            auto* cl = new QVBoxLayout(card);
            cl->setContentsMargins(10, 8, 10, 8);
            cl->setSpacing(4);
            auto* title = new ElidedLabel(QStringLiteral("评《%1》").arg(c.diaryTitle), card);
            ThemeManager::instance().setSheet(
                title, QStringLiteral("QLabel { color:#2563EB; font-size:11.5px; font-weight:700; "
                                      "background:transparent; border:none; }"));
            auto* bodyLbl = new QLabel(c.content, card);
            bodyLbl->setWordWrap(true);
            ThemeManager::instance().setSheet(
                bodyLbl, QStringLiteral("QLabel { color:#1E293B; font-size:12px; "
                                        "background:transparent; border:none; }"));
            auto* dateLbl = new QLabel(c.date, card);
            ThemeManager::instance().setSheet(
                dateLbl, QStringLiteral("QLabel { color:#64748B; font-size:10.5px; "
                                        "background:transparent; border:none; }"));
            cl->addWidget(title);
            cl->addWidget(bodyLbl);
            cl->addWidget(dateLbl);
            commentsListLayout_->addWidget(card);
        }
    }
    commentsListLayout_->addStretch(1);

    // 若游记为 0 但评论非空，智能切到评论标签，避免第一眼看空白
    switchSubTab(p.diaries.isEmpty() && !p.comments.isEmpty() ? 1 : 0);
}

void TravelerProfilePanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setBrush(dark ? QColor("#111C31") : QColor("#FFFFFF"));
    p.setPen(QPen(dark ? QColor("#1E293B") : QColor("#E2E8F0"), 1.0));
    p.drawRoundedRect(r, 14, 14);
}

// ---------------------------------------------------------------------------
// 6. ConversationRowWidget
// ---------------------------------------------------------------------------
ConversationRowWidget::ConversationRowWidget(const travel::net::ConversationItem& conv,
                                             const QPixmap& avatar,
                                             bool selected,
                                             QWidget* parent)
    : QFrame(parent), conv_(conv), selected_(selected) {
    isNotice_ = conv.lastMessage.startsWith(QStringLiteral("🔔"));
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(68);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(12, 10, 12, 10);
    row->setSpacing(10);

    auto* avHost = new QWidget(this);
    avHost->setFixedSize(44, 44);
    auto* avLbl = new QLabel(avHost);
    avLbl->setGeometry(0, 0, 44, 44);
    avLbl->setPixmap(avatar);

    if (isNotice_) {
        auto* bellDot = new QLabel(avHost);
        bellDot->setFixedSize(18, 18);
        bellDot->move(27, 27);
        bellDot->setAlignment(Qt::AlignCenter);
        bellDot->setPixmap(makeSocialIconPixmap(SocialIconKind::Bell, 10, Qt::white));
        ThemeManager::instance().setSheet(
            bellDot, QStringLiteral("QLabel { background:#F59E0B; border:2px solid #FFFFFF; "
                                    "border-radius:9px; }"));
    }

    auto* midCol = new QVBoxLayout();
    midCol->setSpacing(4);

    auto* topLine = new QHBoxLayout();
    topLine->setSpacing(6);
    auto* nameLbl = new ElidedLabel(conv.peerName, this);
    ThemeManager::instance().setSheet(
        nameLbl, QStringLiteral("QLabel { color:#0F172A; font-size:13.5px; font-weight:700; "
                                "background:transparent; border:none; }"));
    auto* timeLbl = new QLabel(formatRelativeSocialTime(conv.lastTime), this);
    timeLbl->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    ThemeManager::instance().setSheet(
        timeLbl, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                                "background:transparent; border:none; }"));
    topLine->addWidget(nameLbl, 1);
    topLine->addWidget(timeLbl);

    auto* botLine = new QHBoxLayout();
    botLine->setSpacing(6);
    QString preview = conv.lastMessage;
    preview.replace(QLatin1Char('\n'), QLatin1Char(' '));
    if (isNotice_) {
        preview.remove(0, QStringLiteral("🔔").size());
        preview = QStringLiteral("[互动通知] ") + preview.trimmed();
    }
    auto* msgLbl = new ElidedLabel(preview.isEmpty() ? QStringLiteral("点击开始对话") : preview, this);
    ThemeManager::instance().setSheet(
        msgLbl, QStringLiteral("QLabel { color:%1; font-size:12px; "
                               "background:transparent; border:none; }")
                    .arg(isNotice_ ? QStringLiteral("#D97706") : QStringLiteral("#475569")));
    botLine->addWidget(msgLbl, 1);

    if (conv.unreadCount > 0) {
        auto* badge = new QLabel(
            conv.unreadCount > 99 ? QStringLiteral("99+") : QString::number(conv.unreadCount), this);
        badge->setAlignment(Qt::AlignCenter);
        badge->setMinimumWidth(19);
        badge->setFixedHeight(18);
        badge->setStyleSheet(QStringLiteral(
            "QLabel { background:#EF4444; color:#FFFFFF; border-radius:9px; "
            "padding:0px 5px; font-size:10.5px; font-weight:800; }"));
        ThemeManager::instance().markDarkScope(badge);
        botLine->addWidget(badge);
    }

    midCol->addLayout(topLine);
    midCol->addLayout(botLine);

    row->addWidget(avHost);
    row->addLayout(midCol, 1);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void ConversationRowWidget::setSelected(bool selected) {
    if (selected_ == selected) return;
    selected_ = selected;
    update();
}

void ConversationRowWidget::enterEvent(QEnterEvent* event) {
    hovered_ = true;
    update();
    QFrame::enterEvent(event);
}

void ConversationRowWidget::leaveEvent(QEvent* event) {
    hovered_ = false;
    update();
    QFrame::leaveEvent(event);
}

void ConversationRowWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit clicked(conv_.peerUid);
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void ConversationRowWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(2, 1, -2, -1);

    if (selected_) {
        p.setBrush(dark ? QColor("#172554") : QColor("#EFF6FF"));
        p.setPen(QPen(dark ? QColor("#3B82F6") : QColor("#BFDBFE"), 1.0));
        p.drawRoundedRect(r, 11, 11);

        // 左侧品牌竖条指示器
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#2563EB"));
        p.drawRoundedRect(QRectF(r.left() + 3, r.top() + 14, 3.2, r.height() - 28), 1.6, 1.6);
    } else if (hovered_) {
        p.setBrush(dark ? QColor("#16233D") : QColor("#F8FAFC"));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(r, 11, 11);
    }
}

// ---------------------------------------------------------------------------
// 7. ChatTimeDivider & ChatBubbleWidget
// ---------------------------------------------------------------------------
ChatTimeDivider::ChatTimeDivider(qint64 epochSec, QWidget* parent) : QWidget(parent) {
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 6, 0, 4);
    lay->addStretch(1);

    auto* pill = new QLabel(formatChatDividerTime(epochSec), this);
    ThemeManager::instance().setSheet(
        pill, QStringLiteral("QLabel { background:#E2E8F0; color:#64748B; border-radius:9px; "
                             "padding:2px 10px; font-size:11px; font-weight:600; }"));
    lay->addWidget(pill);
    lay->addStretch(1);
}

ChatBubbleWidget::ChatBubbleWidget(const travel::net::DirectMessageItem& msg,
                                   const QPixmap& avatar,
                                   bool showSenderName,
                                   bool showReadReceipt,
                                   QWidget* parent)
    : QWidget(parent), isMine_(msg.isMine), senderUid_(msg.senderUid) {
    isNotice_ = !msg.isMine && msg.content.startsWith(QStringLiteral("🔔"));

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(10, 3, 10, 3);
    root->setSpacing(9);

    auto makeAvatar = [&]() {
        auto* av = new ClickableAvatarLabel(this);
        av->setFixedSize(34, 34);
        av->setPixmap(avatar);
        if (!isMine_) {
            av->setCursor(Qt::PointingHandCursor);
            av->setToolTip(QStringLiteral("查看 %1 的主页").arg(msg.senderName));
            av->onClick = [this]() { emit avatarClicked(senderUid_); };
        }
        return av;
    };

    auto* col = new QVBoxLayout();
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(3);

    if (!isMine_ && showSenderName && !isNotice_) {
        auto* senderLbl = new QLabel(msg.senderName, this);
        ThemeManager::instance().setSheet(
            senderLbl, QStringLiteral("QLabel { color:#64748B; font-size:11px; font-weight:600; "
                                      "padding-left:2px; background:transparent; border:none; }"));
        col->addWidget(senderLbl, 0, Qt::AlignLeft);
    }

    auto* bubble = new SpeechBubbleFrame(isMine_, isNotice_, this);
    bubbleFrame_ = bubble;
    bubble->setMaximumWidth(480);
    auto* bLay = new QVBoxLayout(bubble);
    bLay->setContentsMargins(13, 9, 13, 9);
    bLay->setSpacing(5);

    if (isNotice_) {
        auto* headerRow = new QHBoxLayout();
        headerRow->setSpacing(6);
        auto* icon = new QLabel(bubble);
        icon->setPixmap(makeSocialIconPixmap(SocialIconKind::Bell, 14, QColor("#D97706")));
        auto* title = new QLabel(QStringLiteral("互动提醒"), bubble);
        ThemeManager::instance().setSheet(
            title, QStringLiteral("QLabel { color:#B45309; font-size:11.5px; font-weight:800; "
                                  "background:transparent; border:none; }"));
        headerRow->addWidget(icon);
        headerRow->addWidget(title);
        headerRow->addStretch(1);
        bLay->addLayout(headerRow);
    }

    QString displayText = msg.content;
    if (isNotice_) {
        displayText.remove(0, QStringLiteral("🔔").size());
        displayText = displayText.trimmed();
    }

    auto* textLbl = new QLabel(displayText, bubble);
    textLbl->setWordWrap(true);
    textLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (isMine_) {
        ThemeManager::instance().markDarkScope(textLbl);
        textLbl->setStyleSheet(QStringLiteral(
            "QLabel { color:#FFFFFF; font-size:13px; line-height:1.45; "
            "background:transparent; border:none; }"));
    } else if (isNotice_) {
        ThemeManager::instance().setSheet(
            textLbl, QStringLiteral("QLabel { color:#78350F; font-size:12.5px; line-height:1.45; "
                                    "background:transparent; border:none; }"));
    } else {
        ThemeManager::instance().setSheet(
            textLbl, QStringLiteral("QLabel { color:#0F172A; font-size:13px; line-height:1.45; "
                                    "background:transparent; border:none; }"));
    }
    bLay->addWidget(textLbl);

    col->addWidget(bubble, 0, isMine_ ? Qt::AlignRight : Qt::AlignLeft);

    if (isMine_ && showReadReceipt) {
        auto* statusLbl = new QLabel(
            msg.isRead ? QStringLiteral("已读") : QStringLiteral("已送达"), this);
        ThemeManager::instance().setSheet(
            statusLbl, QStringLiteral("QLabel { color:%1; font-size:10.5px; font-weight:600; "
                                      "padding-right:4px; background:transparent; border:none; }")
                           .arg(msg.isRead ? QStringLiteral("#10B981") : QStringLiteral("#94A3B8")));
        col->addWidget(statusLbl, 0, Qt::AlignRight);
    }

    if (isMine_) {
        root->addStretch(1);
        root->addLayout(col);
        root->addWidget(makeAvatar(), 0, Qt::AlignTop);
    } else {
        root->addWidget(makeAvatar(), 0, Qt::AlignTop);
        root->addLayout(col);
        root->addStretch(1);
    }
}

void ChatBubbleWidget::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
}

// ---------------------------------------------------------------------------
// 8. ChatComposerEdit
// ---------------------------------------------------------------------------
ChatComposerEdit::ChatComposerEdit(QWidget* parent) : QPlainTextEdit(parent) {
    setPlaceholderText(QStringLiteral("输入私信内容..."));
    setTabChangesFocus(true);
    setFrameShape(QFrame::NoFrame);
    setMinimumHeight(56);
    setMaximumHeight(82);
}

void ChatComposerEdit::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        !(event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier))) {
        emit sendRequested();
        event->accept();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

}  // namespace travel::ui
