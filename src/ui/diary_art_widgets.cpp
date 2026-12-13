#include "diary_art_widgets.h"

#include <QEnterEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>

#include "motion.h"
#include "theme.h"

namespace travel::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;

QColor mixColor(const QColor& a, const QColor& b, qreal t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor(static_cast<int>(std::lround(a.red() + (b.red() - a.red()) * t)),
                  static_cast<int>(std::lround(a.green() + (b.green() - a.green()) * t)),
                  static_cast<int>(std::lround(a.blue() + (b.blue() - a.blue()) * t)),
                  static_cast<int>(std::lround(a.alpha() + (b.alpha() - a.alpha()) * t)));
}

QPainterPath makeFivePointStarPath(const QPointF& center, qreal outerR, qreal innerR) {
    QPainterPath path;
    for (int i = 0; i < 10; ++i) {
        const qreal r = (i % 2 == 0) ? outerR : innerR;
        const qreal angle = -kPi / 2.0 + i * (kPi / 5.0);
        const QPointF pt(center.x() + std::cos(angle) * r, center.y() + std::sin(angle) * r);
        if (i == 0) {
            path.moveTo(pt);
        } else {
            path.lineTo(pt);
        }
    }
    path.closeSubpath();
    return path;
}

}  // namespace

DiaryMoodPalette diaryMoodFor(const DiaryEntry& entry) {
    QString hay = QString::fromStdString(entry.destination + " " + entry.title);
    for (const auto& t : entry.tags) {
        hay += QLatin1Char(' ') + QString::fromStdString(t);
    }
    auto hasAny = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) {
            if (hay.contains(QString::fromUtf8(k))) return true;
        }
        return false;
    };

    if (hasAny({"故宫", "颐和园", "长城", "兵马俑", "莫高窟", "古建", "历史", "红墙", "博物", "古城", "城墙", "寺"})) {
        return {QStringLiteral("朱砂丹青"),
                QColor(0x6b, 0x1d, 0x1d), QColor(0x9a, 0x34, 0x12), QColor(0xc2, 0x59, 0x14),
                QColor(0xc2, 0x41, 0x0c), QColor(0xff, 0xf3, 0xe8), QColor(0x9a, 0x34, 0x12), 1};
    }
    if (hasAny({"鼓浪屿", "三亚", "海岛", "海滨", "厦门", "青岛", "大海", "普陀", "海岸", "沙滩"})) {
        return {QStringLiteral("蔚蓝潮汐"),
                QColor(0x0c, 0x4a, 0x6e), QColor(0x03, 0x69, 0xa1), QColor(0x08, 0x91, 0xb2),
                QColor(0x02, 0x84, 0xc7), QColor(0xe8, 0xf6, 0xff), QColor(0x03, 0x69, 0xa1), 2};
    }
    if (hasAny({"乌镇", "周庄", "水乡", "江南", "苏州", "西湖", "丽江", "大理", "凤凰", "烟雨", "平遥"})) {
        return {QStringLiteral("烟雨靛青"),
                QColor(0x1b, 0x36, 0x5d), QColor(0x2d, 0x51, 0x75), QColor(0x47, 0x55, 0x69),
                QColor(0x2b, 0x5c, 0x8f), QColor(0xed, 0xf4, 0xfb), QColor(0x1e, 0x40, 0xaf), 3};
    }
    if (hasAny({"北京邮电", "清华", "北大", "武汉大学", "厦门大学", "复旦", "高校", "校园", "大学"})) {
        return {QStringLiteral("学院藏蓝"),
                QColor(0x1e, 0x1b, 0x4b), QColor(0x31, 0x2e, 0x81), QColor(0x25, 0x63, 0xeb),
                QColor(0x43, 0x38, 0xca), QColor(0xee, 0xf2, 0xff), QColor(0x37, 0x30, 0xa3), 5};
    }
    if (hasAny({"成都", "重庆", "上海", "外滩", "广州", "长沙", "哈尔滨", "美食", "夜景", "火锅", "都市"})) {
        return {QStringLiteral("暮光琥珀"),
                QColor(0x4a, 0x1d, 0x6b), QColor(0x88, 0x13, 0x56), QColor(0xc2, 0x41, 0x0c),
                QColor(0xbe, 0x18, 0x5d), QColor(0xfd, 0xf2, 0xf8), QColor(0x9d, 0x17, 0x4d), 4};
    }
    // 默认：青绿山水
    return {QStringLiteral("青绿山水"),
            QColor(0x06, 0x4e, 0x3b), QColor(0x0f, 0x76, 0x6e), QColor(0x02, 0x84, 0xc7),
            QColor(0x0d, 0x94, 0x88), QColor(0xe6, 0xfb, 0xf7), QColor(0x0f, 0x76, 0x6e), 0};
}

QPixmap makeVectorStarPixmap(int sizePx, const QColor& color) {
    const int dpr = 2;
    QPixmap pix(sizePx * dpr, sizePx * dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal cx = sizePx * dpr * 0.5;
    const qreal cy = sizePx * dpr * 0.52;
    const qreal r = sizePx * dpr * 0.44;
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPath(makeFivePointStarPath(QPointF(cx, cy), r, r * 0.45));
    p.end();
    pix.setDevicePixelRatio(dpr);
    return pix;
}

QPixmap makeVectorFlamePixmap(int sizePx, const QColor& color) {
    const int dpr = 2;
    QPixmap pix(sizePx * dpr, sizePx * dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal s = sizePx * dpr;
    QPainterPath flame;
    flame.moveTo(s * 0.52, s * 0.10);
    flame.cubicTo(s * 0.78, s * 0.34, s * 0.86, s * 0.58, s * 0.74, s * 0.78);
    flame.cubicTo(s * 0.64, s * 0.92, s * 0.36, s * 0.92, s * 0.26, s * 0.76);
    flame.cubicTo(s * 0.16, s * 0.60, s * 0.24, s * 0.40, s * 0.36, s * 0.30);
    flame.cubicTo(s * 0.36, s * 0.42, s * 0.44, s * 0.44, s * 0.46, s * 0.36);
    flame.cubicTo(s * 0.48, s * 0.24, s * 0.50, s * 0.18, s * 0.52, s * 0.10);
    flame.closeSubpath();
    QLinearGradient g(0, s * 0.1, 0, s * 0.92);
    g.setColorAt(0.0, color.lighter(125));
    g.setColorAt(1.0, color);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawPath(flame);
    p.end();
    pix.setDevicePixelRatio(dpr);
    return pix;
}

QPixmap makeVectorCommentPixmap(int sizePx, const QColor& color) {
    const int dpr = 2;
    QPixmap pix(sizePx * dpr, sizePx * dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal s = sizePx * dpr;
    QPen pen(color, std::max(1.8, s * 0.095), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    QPainterPath bubble;
    bubble.moveTo(s * 0.24, s * 0.20);
    bubble.lineTo(s * 0.76, s * 0.20);
    bubble.quadTo(s * 0.88, s * 0.20, s * 0.88, s * 0.34);
    bubble.lineTo(s * 0.88, s * 0.60);
    bubble.quadTo(s * 0.88, s * 0.74, s * 0.74, s * 0.74);
    bubble.lineTo(s * 0.42, s * 0.74);
    bubble.lineTo(s * 0.22, s * 0.88);
    bubble.lineTo(s * 0.26, s * 0.74);
    bubble.quadTo(s * 0.12, s * 0.74, s * 0.12, s * 0.60);
    bubble.lineTo(s * 0.12, s * 0.34);
    bubble.quadTo(s * 0.12, s * 0.20, s * 0.24, s * 0.20);
    p.drawPath(bubble);
    p.end();
    pix.setDevicePixelRatio(dpr);
    return pix;
}

QPixmap makeVectorPinPixmap(int sizePx, const QColor& color) {
    const int dpr = 2;
    QPixmap pix(sizePx * dpr, sizePx * dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal s = sizePx * dpr;
    QPainterPath pin;
    pin.moveTo(s * 0.50, s * 0.90);
    pin.cubicTo(s * 0.24, s * 0.62, s * 0.18, s * 0.48, s * 0.18, s * 0.38);
    pin.arcTo(QRectF(s * 0.18, s * 0.08, s * 0.64, s * 0.60), 180, -180);
    pin.cubicTo(s * 0.82, s * 0.48, s * 0.76, s * 0.62, s * 0.50, s * 0.90);
    pin.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPath(pin);
    p.setBrush(QColor(255, 255, 255, 215));
    p.drawEllipse(QPointF(s * 0.50, s * 0.37), s * 0.12, s * 0.12);
    p.end();
    pix.setDevicePixelRatio(dpr);
    return pix;
}

// ===========================================================================
// ElidedLabel
// ===========================================================================
ElidedLabel::ElidedLabel(const QString& text, QWidget* parent)
    : QLabel(parent), fullText_(text) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void ElidedLabel::setFullText(const QString& text) {
    fullText_ = text;
    update();
}

QSize ElidedLabel::minimumSizeHint() const {
    const QFontMetrics fm(font());
    return QSize(16, fm.height() + 2);
}

void ElidedLabel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QRect cr = contentsRect();
    const QString elided = fontMetrics().elidedText(fullText_, Qt::ElideRight, cr.width());
    p.setPen(palette().color(foregroundRole()));
    p.drawText(cr, Qt::AlignLeft | Qt::AlignVCenter, elided);
}

// ===========================================================================
// ReactionPillButton
// ===========================================================================
ReactionPillButton::ReactionPillButton(Kind kind, QWidget* parent)
    : QAbstractButton(parent), kind_(kind) {
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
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

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() { update(); });
}

void ReactionPillButton::setCount(int count) {
    if (count_ == count) return;
    count_ = count;
    updateGeometry();
    update();
}

void ReactionPillButton::setActive(bool active, bool animate) {
    const bool changed = (active_ != active);
    active_ = active;
    updateGeometry();
    if (animate && changed) {
        triggerBurst();
    } else {
        update();
    }
}

void ReactionPillButton::setCustomLabel(const QString& label) {
    customLabel_ = label;
    updateGeometry();
    update();
}

void ReactionPillButton::triggerBurst() {
    if (!motion::enabled()) {
        burstP_ = 0.0;
        update();
        return;
    }
    burstAnim_->stop();
    burstAnim_->setStartValue(0.0);
    burstAnim_->setEndValue(1.0);
    burstAnim_->start();
}

void ReactionPillButton::animateHover(qreal target) {
    if (!motion::enabled()) {
        hoverP_ = target;
        update();
        return;
    }
    hoverAnim_->stop();
    hoverAnim_->setStartValue(hoverP_);
    hoverAnim_->setEndValue(target);
    hoverAnim_->start();
}

QSize ReactionPillButton::sizeHint() const {
    QFont f = font();
    f.setPixelSize(12);
    f.setWeight(active_ ? QFont::Bold : QFont::DemiBold);
    const QFontMetrics fm(f);
    QString lbl;
    if (!customLabel_.isEmpty()) {
        lbl = customLabel_;
    } else if (kind_ == Kind::Reply) {
        lbl = active_ ? QStringLiteral("回复中") : QStringLiteral("回复");
    } else {
        lbl = QString::number(count_);
    }
    const int textW = fm.horizontalAdvance(lbl);
    // 左留白(11) + 图标(16) + 间距(6) + 文字 + 右留白(12)
    return QSize(std::max(58, 11 + 16 + 6 + textW + 12), 28);
}

void ReactionPillButton::enterEvent(QEnterEvent* event) {
    animateHover(1.0);
    QAbstractButton::enterEvent(event);
}

void ReactionPillButton::leaveEvent(QEvent* event) {
    pressed_ = false;
    animateHover(0.0);
    QAbstractButton::leaveEvent(event);
}

void ReactionPillButton::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pressed_ = true;
        update();
    }
    QAbstractButton::mousePressEvent(event);
}

void ReactionPillButton::mouseReleaseEvent(QMouseEvent* event) {
    pressed_ = false;
    update();
    QAbstractButton::mouseReleaseEvent(event);
}

void ReactionPillButton::drawLikeIcon(QPainter& p, const QPointF& c, qreal s, bool filled,
                                      const QColor& stroke, const QColor& fillA,
                                      const QColor& fillB) const {
    p.save();
    p.translate(c);
    // 16x16 精密拇指赞矢量轮廓（独立袖口 + 舒展指节曲线）
    const qreal k = s / 16.0;
    p.scale(k, k);
    p.translate(-8.0, -8.0);

    // 左侧袖口
    QPainterPath cuff;
    cuff.addRoundedRect(QRectF(1.6, 7.0, 2.9, 6.8), 1.1, 1.1);

    // 拇指与手掌主体
    QPainterPath hand;
    hand.moveTo(5.6, 7.3);
    hand.lineTo(8.3, 2.5);
    hand.cubicTo(8.9, 1.5, 10.6, 1.8, 10.6, 3.2);
    hand.lineTo(10.1, 6.1);
    hand.lineTo(13.0, 6.1);
    hand.cubicTo(14.3, 6.1, 14.9, 7.2, 14.5, 8.4);
    hand.lineTo(13.4, 12.2);
    hand.cubicTo(13.1, 13.2, 12.3, 13.8, 11.2, 13.8);
    hand.lineTo(6.3, 13.8);
    hand.cubicTo(5.8, 13.8, 5.5, 13.4, 5.5, 12.9);
    hand.closeSubpath();

    if (filled) {
        QLinearGradient grad(2.0, 2.0, 14.5, 14.0);
        grad.setColorAt(0.0, fillA);
        grad.setColorAt(1.0, fillB);
        p.setPen(QPen(fillB.darker(108), 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(grad);
        p.drawPath(cuff);
        p.drawPath(hand);
        // 细腻高光点睛
        p.setPen(QPen(QColor(255, 255, 255, 150), 1.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.8, 3.5), QPointF(7.6, 5.8));
    } else {
        p.setPen(QPen(stroke, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(cuff);
        p.drawPath(hand);
    }
    p.restore();
}

void ReactionPillButton::drawDislikeIcon(QPainter& p, const QPointF& c, qreal s, bool filled,
                                         const QColor& stroke, const QColor& fillA,
                                         const QColor& fillB) const {
    p.save();
    p.translate(c);
    // 垂直镜像并微调重心，保持与赞图标完全一致的光学比例
    p.scale(1.0, -1.0);
    drawLikeIcon(p, QPointF(0.0, -0.3), s, filled, stroke, fillA, fillB);
    p.restore();
}

void ReactionPillButton::drawReplyIcon(QPainter& p, const QPointF& c, qreal s, bool filled,
                                       const QColor& stroke, const QColor& fillA,
                                       const QColor& fillB) const {
    p.save();
    p.translate(c);
    const qreal k = s / 16.0;
    p.scale(k, k);
    p.translate(-8.0, -8.0);

    // 精雕圆润对话气泡 + 内嵌优雅折返回复箭头
    QPainterPath bubble;
    bubble.moveTo(3.6, 2.3);
    bubble.lineTo(12.4, 2.3);
    bubble.quadTo(14.6, 2.3, 14.6, 4.5);
    bubble.lineTo(14.6, 9.6);
    bubble.quadTo(14.6, 11.8, 12.4, 11.8);
    bubble.lineTo(6.9, 11.8);
    bubble.lineTo(3.5, 14.2);
    bubble.lineTo(4.0, 11.8);
    bubble.lineTo(3.6, 11.8);
    bubble.quadTo(1.4, 11.8, 1.4, 9.6);
    bubble.lineTo(1.4, 4.5);
    bubble.quadTo(1.4, 2.3, 3.6, 2.3);
    bubble.closeSubpath();

    if (filled) {
        QLinearGradient grad(1.5, 2.0, 14.5, 13.5);
        grad.setColorAt(0.0, fillA);
        grad.setColorAt(1.0, fillB);
        p.setPen(QPen(fillB.darker(108), 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(grad);
        p.drawPath(bubble);
        // 内部白色精致折返箭标
        p.setPen(QPen(QColor(255, 255, 255, 235), 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath arrow;
        arrow.moveTo(7.4, 5.2);
        arrow.lineTo(5.2, 7.0);
        arrow.lineTo(7.4, 8.8);
        p.drawPath(arrow);
        QPainterPath tail;
        tail.moveTo(5.6, 7.0);
        tail.cubicTo(8.8, 7.0, 10.6, 7.6, 10.8, 9.4);
        p.drawPath(tail);
    } else {
        p.setPen(QPen(stroke, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(bubble);
        // 气泡内三颗微距艺术韵律圆点（或柔和悬停箭头）
        p.setPen(Qt::NoPen);
        p.setBrush(stroke);
        const qreal dotR = 0.95;
        p.drawEllipse(QPointF(5.2, 7.0), dotR, dotR);
        p.drawEllipse(QPointF(8.0, 7.0), dotR, dotR);
        p.drawEllipse(QPointF(10.8, 7.0), dotR, dotR);
    }
    p.restore();
}

void ReactionPillButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.8, 0.8, -0.8, -0.8);
    const qreal rad = r.height() * 0.5;

    // 语义调色盘：赞=暖珊瑚玫瑰红 / 踩=沉稳赤陶绯红 / 回复=晴空靛青
    QColor idleBg = dark ? QColor(0x1e, 0x26, 0x36) : QColor(0xf6, 0xf7, 0xfb);
    QColor idleBorder = dark ? QColor(0x31, 0x3d, 0x52) : QColor(0xe5, 0xe9, 0xf2);
    QColor idleText = dark ? QColor(0xa6, 0xb5, 0xc9) : QColor(0x52, 0x60, 0x75);

    QColor hoverBg, hoverBorder, accentText, fillA, fillB, sparkColor;
    if (kind_ == Kind::Like) {
        hoverBg = dark ? QColor(0x3b, 0x1d, 0x28) : QColor(0xff, 0xf1, 0xf2);
        hoverBorder = dark ? QColor(0x9f, 0x12, 0x39) : QColor(0xfd, 0xa4, 0xaf);
        accentText = dark ? QColor(0xfb, 0x71, 0x85) : QColor(0xe1, 0x1d, 0x48);
        fillA = QColor(0xfb, 0x71, 0x85);
        fillB = QColor(0xe1, 0x1d, 0x48);
        sparkColor = QColor(0xf4, 0x3f, 0x5e);
    } else if (kind_ == Kind::Dislike) {
        hoverBg = dark ? QColor(0x35, 0x24, 0x1f) : QColor(0xfe, 0xf2, 0xf2);
        hoverBorder = dark ? QColor(0x88, 0x36, 0x2e) : QColor(0xfc, 0xa5, 0xa5);
        accentText = dark ? QColor(0xf8, 0x71, 0x71) : QColor(0xb9, 0x1c, 0x1c);
        fillA = QColor(0xef, 0x44, 0x44);
        fillB = QColor(0xb9, 0x1c, 0x1c);
        sparkColor = QColor(0xdc, 0x26, 0x26);
    } else {
        hoverBg = dark ? QColor(0x17, 0x2c, 0x44) : QColor(0xec, 0xf6, 0xff);
        hoverBorder = dark ? QColor(0x03, 0x69, 0xa1) : QColor(0x7d, 0xd3, 0xfc);
        accentText = dark ? QColor(0x38, 0xbd, 0xf8) : QColor(0x03, 0x69, 0xa1);
        fillA = QColor(0x0e, 0xa5, 0xe9);
        fillB = QColor(0x25, 0x63, 0xeb);
        sparkColor = QColor(0x0e, 0xa5, 0xe9);
    }

    const qreal activeMix = active_ ? 1.0 : hoverP_;
    QColor bg = mixColor(idleBg, hoverBg, activeMix);
    QColor border = mixColor(idleBorder, hoverBorder, activeMix);
    QColor fg = mixColor(idleText, accentText, activeMix);

    // 轻微按压反馈缩放
    if (pressed_) {
        p.translate(r.center());
        p.scale(0.96, 0.96);
        p.translate(-r.center());
    }

    // 胶囊底板
    p.setPen(QPen(border, active_ ? 1.25 : 1.0));
    p.setBrush(bg);
    p.drawRoundedRect(r, rad, rad);

    // 图标位置与交互动效变换
    const QPointF iconCenter(r.left() + 18.0, r.center().y());
    const qreal t = burstP_;

    // 点击波纹与星芒粒子（仅在动画进行期 t ∈ (0, 1) 绘制）
    if (t > 0.001 && t < 0.999) {
        const qreal fade = 1.0 - t;
        QColor ringC = sparkColor;
        ringC.setAlphaF(0.42 * fade);
        p.setPen(QPen(ringC, 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(iconCenter, 5.0 + t * 11.0, 5.0 + t * 11.0);

        if (kind_ == Kind::Like) {
            // 6 颗艺术微粒向四周散开
            p.setPen(Qt::NoPen);
            for (int i = 0; i < 6; ++i) {
                const qreal ang = -kPi / 2.0 + i * (kPi / 3.0) + 0.22;
                const qreal dist = 6.5 + t * 11.5;
                const QPointF pt(iconCenter.x() + std::cos(ang) * dist,
                                 iconCenter.y() + std::sin(ang) * dist);
                QColor dotC = (i % 2 == 0) ? fillA : QColor(0xf5, 0x9e, 0x0b);
                dotC.setAlphaF(0.88 * fade);
                p.setBrush(dotC);
                const qreal dr = 1.8 * fade + 0.5;
                p.drawEllipse(pt, dr, dr);
            }
        }
    }

    p.save();
    p.translate(iconCenter);
    if (t > 0.001 && t < 0.999) {
        if (kind_ == Kind::Like) {
            // 欢快上扬弹跳 + 轻微左倾
            const qreal pop = 1.0 + std::sin(t * kPi) * 0.32;
            const qreal tilt = -std::sin(t * kPi) * 14.0;
            p.rotate(tilt);
            p.scale(pop, pop);
        } else if (kind_ == Kind::Dislike) {
            // 沉稳下沉微震
            const qreal shake = std::sin(t * 3.0 * kPi) * (1.0 - t) * 2.6;
            const qreal drop = std::sin(t * kPi) * 2.2;
            p.translate(shake, drop);
            const qreal sc = 1.0 + std::sin(t * kPi) * 0.14;
            p.scale(sc, sc);
        } else {
            // 轻盈右推回复呼应
            const qreal nudge = std::sin(t * kPi) * 3.0;
            p.translate(nudge, 0.0);
        }
    } else if (hoverP_ > 0.01) {
        const qreal sc = 1.0 + hoverP_ * 0.08;
        p.scale(sc, sc);
    }

    const bool drawFilled = active_ || (kind_ == Kind::Reply && hoverP_ > 0.65);
    if (kind_ == Kind::Like) {
        drawLikeIcon(p, QPointF(0, 0), 15.0, drawFilled, fg, fillA, fillB);
    } else if (kind_ == Kind::Dislike) {
        drawDislikeIcon(p, QPointF(0, 0), 15.0, drawFilled, fg, fillA, fillB);
    } else {
        drawReplyIcon(p, QPointF(0, 0), 15.0, drawFilled, fg, fillA, fillB);
    }
    p.restore();

    // 文字 / 计数
    QFont f = font();
    f.setPixelSize(12);
    f.setWeight(active_ ? QFont::Bold : QFont::DemiBold);
    p.setFont(f);
    p.setPen(fg);
    QString lbl;
    if (!customLabel_.isEmpty()) {
        lbl = customLabel_;
    } else if (kind_ == Kind::Reply) {
        lbl = active_ ? QStringLiteral("回复中") : QStringLiteral("回复");
    } else {
        lbl = QString::number(count_);
    }
    const QRectF textRect(r.left() + 32.0, r.top(), r.width() - 40.0, r.height());
    p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, lbl);
}

// ===========================================================================
// DiaryHeroBanner
// ===========================================================================
DiaryHeroBanner::DiaryHeroBanner(const DiaryEntry& entry,
                                 const QPixmap& authorAvatar,
                                 const QString& ipBadge,
                                 const QString& sourceBadge,
                                 QWidget* parent)
    : QWidget(parent), mood_(diaryMoodFor(entry)) {
    ThemeManager::instance().markDarkScope(this);
    setAttribute(Qt::WA_StyledBackground, false);

    auto* vbox = new QVBoxLayout(this);
    vbox->setContentsMargins(20, 12, 20, 12);
    vbox->setSpacing(6);

    // 顶部一行：作者头像 + 作者名 + 目的地胶囊 + 主题色调签 + IP/来源
    auto* metaRow = new QHBoxLayout();
    metaRow->setSpacing(8);

    auto* avLbl = new QLabel(this);
    avLbl->setFixedSize(28, 28);
    avLbl->setPixmap(authorAvatar);
    avLbl->setStyleSheet(QStringLiteral(
        "border:1.5px solid rgba(255,255,255,0.65); border-radius:14px; background:transparent;"));
    metaRow->addWidget(avLbl);

    auto* authorLbl = new QLabel(QString::fromStdString(entry.authorName), this);
    authorLbl->setStyleSheet(QStringLiteral(
        "color:#ffffff; font-size:13px; font-weight:700; background:transparent; border:none;"));
    metaRow->addWidget(authorLbl);

    auto* destPill = new QLabel(QString::fromStdString(entry.destination), this);
    destPill->setStyleSheet(QStringLiteral(
        "color:#ffffff; background:rgba(255,255,255,0.18); border:1px solid rgba(255,255,255,0.28);"
        "border-radius:10px; padding:2px 10px; font-size:11.5px; font-weight:600;"));
    metaRow->addWidget(destPill);

    auto* moodPill = new QLabel(QStringLiteral("✦ ") + mood_.themeName, this);
    moodPill->setStyleSheet(QStringLiteral(
        "color:rgba(255,255,255,0.90); background:rgba(0,0,0,0.16); border-radius:10px;"
        "padding:2px 9px; font-size:11px; font-weight:600; border:none;"));
    metaRow->addWidget(moodPill);

    auto* ipLbl = new ElidedLabel(QStringLiteral("· %1 · %2").arg(ipBadge, sourceBadge), this);
    ipLbl->setStyleSheet(QStringLiteral(
        "color:rgba(255,255,255,0.78); font-size:11.5px; background:transparent; border:none;"));
    metaRow->addWidget(ipLbl, 1);
    vbox->addLayout(metaRow);

    // 杂志级展示标题
    auto* titleLbl = new QLabel(QString::fromStdString(entry.title), this);
    titleLbl->setWordWrap(true);
    titleLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titleLbl->setStyleSheet(QStringLiteral(
        "color:#ffffff; font-size:19.5px; font-weight:800; letter-spacing:0.4px;"
        "background:transparent; border:none;"));
    vbox->addWidget(titleLbl);

    // 底部磨砂统计胶囊条
    auto* statsRow = new QHBoxLayout();
    statsRow->setSpacing(10);

    auto makeStatPill = [this](const QPixmap& iconPix, const QString& text) {
        auto* chip = new QFrame(this);
        chip->setStyleSheet(QStringLiteral(
            "QFrame { background:rgba(255,255,255,0.15); border:1px solid rgba(255,255,255,0.24);"
            "border-radius:11px; }"));
        auto* lay = new QHBoxLayout(chip);
        lay->setContentsMargins(10, 4, 11, 4);
        lay->setSpacing(5);
        auto* ic = new QLabel(chip);
        ic->setPixmap(iconPix);
        ic->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
        lay->addWidget(ic);
        auto* tx = new QLabel(text, chip);
        tx->setStyleSheet(QStringLiteral(
            "color:#ffffff; font-size:12px; font-weight:700; background:transparent; border:none;"));
        lay->addWidget(tx);
        return chip;
    };

    statsRow->addWidget(makeStatPill(
        makeVectorStarPixmap(14, QColor(0xfb, 0xbf, 0x24)),
        QStringLiteral("%1 分 · %2 人评").arg(entry.averageRating(), 0, 'f', 2).arg(entry.ratingCount)));
    statsRow->addWidget(makeStatPill(
        makeVectorFlamePixmap(14, QColor(0xfb, 0x92, 0x3c)),
        QStringLiteral("热度 %1").arg(entry.views)));
    statsRow->addWidget(makeStatPill(
        makeVectorCommentPixmap(14, QColor(0xe0, 0xf2, 0xfe)),
        QStringLiteral("%1 条游记点评").arg(entry.comments.size())));
    statsRow->addStretch(1);
    vbox->addLayout(statsRow);
}

void DiaryHeroBanner::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath clip;
    clip.addRoundedRect(r, 16.0, 16.0);
    p.setClipPath(clip);

    // 三段艺术渐变底色
    QLinearGradient bg(r.topLeft(), r.bottomRight());
    bg.setColorAt(0.0, mood_.gradStart);
    bg.setColorAt(0.55, mood_.gradMid);
    bg.setColorAt(1.0, mood_.gradEnd);
    p.fillRect(r, bg);

    // 右上角柔和晨光晕染
    QRadialGradient glow(QPointF(r.right() - r.width() * 0.14, r.top() + r.height() * 0.18),
                         r.width() * 0.42);
    glow.setColorAt(0.0, QColor(255, 255, 255, 44));
    glow.setColorAt(0.5, QColor(255, 255, 255, 14));
    glow.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.fillRect(r, glow);

    // 叠层艺术山水/波纹剪影（右侧低饱和留白，不干扰左侧文字阅读）
    QPainterPath ridge1;
    ridge1.moveTo(r.left() + r.width() * 0.35, r.bottom() + 4);
    ridge1.cubicTo(r.left() + r.width() * 0.52, r.bottom() - r.height() * 0.44,
                   r.left() + r.width() * 0.70, r.bottom() - r.height() * 0.14,
                   r.right() + 6, r.bottom() - r.height() * 0.56);
    ridge1.lineTo(r.right() + 6, r.bottom() + 4);
    ridge1.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 18));
    p.drawPath(ridge1);

    QPainterPath ridge2;
    ridge2.moveTo(r.left() + r.width() * 0.54, r.bottom() + 4);
    ridge2.cubicTo(r.left() + r.width() * 0.72, r.bottom() - r.height() * 0.28,
                   r.left() + r.width() * 0.84, r.bottom() - r.height() * 0.48,
                   r.right() + 6, r.bottom() - r.height() * 0.22);
    ridge2.lineTo(r.right() + 6, r.bottom() + 4);
    ridge2.closeSubpath();
    p.setBrush(QColor(255, 255, 255, 24));
    p.drawPath(ridge2);

    // 右上角极简罗盘几何纹样（旅行手账美学点睛）
    const QPointF compC(r.right() - 48.0, r.top() + 46.0);
    p.setPen(QPen(QColor(255, 255, 255, 34), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(compC, 26.0, 26.0);
    p.setPen(QPen(QColor(255, 255, 255, 22), 1.0, Qt::DashLine));
    p.drawEllipse(compC, 36.0, 36.0);

    QPainterPath compassStar;
    for (int i = 0; i < 8; ++i) {
        const qreal rad = (i % 2 == 0) ? 18.0 : 5.0;
        const qreal ang = -kPi / 2.0 + i * (kPi / 4.0);
        const QPointF pt(compC.x() + std::cos(ang) * rad, compC.y() + std::sin(ang) * rad);
        if (i == 0) compassStar.moveTo(pt);
        else compassStar.lineTo(pt);
    }
    compassStar.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 32));
    p.drawPath(compassStar);

    // 精致内描边
    p.setClipping(false);
    p.setPen(QPen(QColor(255, 255, 255, 36), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, 16.0, 16.0);
}

// ===========================================================================
// DiaryFeedCardWidget
// ===========================================================================
DiaryFeedCardWidget::DiaryFeedCardWidget(const DiaryEntry& entry,
                                         bool selected,
                                         const QPixmap& authorAvatar,
                                         QWidget* parent)
    : QFrame(parent), mood_(diaryMoodFor(entry)), selected_(selected) {
    setObjectName(QStringLiteral("DiaryArtCard"));
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    setAttribute(Qt::WA_StyledBackground, false);

    hoverAnim_ = new QVariantAnimation(this);
    hoverAnim_->setDuration(motion::kFast);
    hoverAnim_->setEasingCurve(motion::easeOut());
    connect(hoverAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        hoverP_ = v.toReal();
        update();
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() { update(); });

    auto* vbox = new QVBoxLayout(this);
    vbox->setContentsMargins(16, 11, 13, 11);
    vbox->setSpacing(6);

    // Row 1: 目的地徽章（弹性不裁断） + 评分星徽 + 热度火徽
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    auto* pinIcon = new QLabel(this);
    pinIcon->setPixmap(makeVectorPinPixmap(13, mood_.accent));
    pinIcon->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    topRow->addWidget(pinIcon);

    auto* destLbl = new ElidedLabel(QString::fromStdString(entry.destination), this);
    destLbl->setStyleSheet(QStringLiteral(
        "color:%1; font-size:11.5px; font-weight:700; background:transparent; border:none;")
                               .arg(mood_.accent.name()));
    topRow->addWidget(destLbl, 1);

    auto* starIcon = new QLabel(this);
    starIcon->setPixmap(makeVectorStarPixmap(13, QColor(0xd9, 0x77, 0x06)));
    starIcon->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    topRow->addWidget(starIcon);

    auto* ratingLbl = new QLabel(QString::number(entry.averageRating(), 'f', 2), this);
    ratingLbl->setStyleSheet(QStringLiteral(
        "color:#b45309; font-size:12px; font-weight:800; background:transparent; border:none;"));
    topRow->addWidget(ratingLbl);

    topRow->addSpacing(3);
    auto* flameIcon = new QLabel(this);
    flameIcon->setPixmap(makeVectorFlamePixmap(13, QColor(0xea, 0x58, 0x0c)));
    flameIcon->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    topRow->addWidget(flameIcon);

    viewsLabel_ = new QLabel(QString::number(entry.views), this);
    viewsLabel_->setObjectName(QStringLiteral("CardViewsLbl"));
    viewsLabel_->setStyleSheet(QStringLiteral(
        "color:#64748b; font-size:11.5px; font-weight:600; background:transparent; border:none;"));
    topRow->addWidget(viewsLabel_);
    vbox->addLayout(topRow);

    // Row 2: 杂志标题（完整双行换行）
    titleLabel_ = new QLabel(QString::fromStdString(entry.title), this);
    titleLabel_->setWordWrap(true);
    titleLabel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    titleLabel_->setStyleSheet(QStringLiteral(
        "color:#0f172a; font-size:13.5px; font-weight:800; background:transparent; border:none;"));
    vbox->addWidget(titleLabel_);

    // Row 3: 自适应省略摘要（绝不右截断半字）
    QString clean = QString::fromStdString(entry.content);
    clean.remove(QStringLiteral("**"));
    clean.replace('\n', ' ');
    clean = clean.simplified();
    excerptLabel_ = new ElidedLabel(clean, this);
    excerptLabel_->setStyleSheet(QStringLiteral(
        "color:#64748b; font-size:11.5px; background:transparent; border:none;"));
    vbox->addWidget(excerptLabel_);

    // Row 4: 作者头像 + 作者 + 评论数 + 主题微标
    auto* metaRow = new QHBoxLayout();
    metaRow->setSpacing(6);

    auto* avLbl = new QLabel(this);
    avLbl->setFixedSize(20, 20);
    avLbl->setPixmap(authorAvatar);
    avLbl->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    metaRow->addWidget(avLbl);

    metaLabel_ = new QLabel(QString::fromStdString(entry.authorName), this);
    metaLabel_->setStyleSheet(QStringLiteral(
        "color:#475569; font-size:11px; font-weight:600; background:transparent; border:none;"));
    metaRow->addWidget(metaLabel_);

    auto* cmtIcon = new QLabel(this);
    cmtIcon->setPixmap(makeVectorCommentPixmap(12, QColor(0x64, 0x74, 0x8b)));
    cmtIcon->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    metaRow->addWidget(cmtIcon);

    auto* cmtCnt = new QLabel(QString::number(entry.comments.size()), this);
    cmtCnt->setStyleSheet(QStringLiteral(
        "color:#64748b; font-size:11px; font-weight:600; background:transparent; border:none;"));
    metaRow->addWidget(cmtCnt);

    metaRow->addStretch(1);

    if (!entry.tags.empty()) {
        auto* tagLbl = new QLabel(QStringLiteral("#") + QString::fromStdString(entry.tags.front()), this);
        tagLbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        tagLbl->setStyleSheet(QStringLiteral(
            "color:%1; background:%2; padding:1px 7px; border-radius:7px;"
            "font-size:10.5px; font-weight:600; border:none;")
                                  .arg(mood_.tagFg.name(), mood_.tagBg.name()));
        metaRow->addWidget(tagLbl);
    }
    vbox->addLayout(metaRow);
}

void DiaryFeedCardWidget::setSelected(bool selected) {
    if (selected_ == selected) return;
    selected_ = selected;
    update();
}

void DiaryFeedCardWidget::updateViews(int views) {
    if (viewsLabel_ != nullptr) {
        viewsLabel_->setText(QString::number(views));
    }
}

void DiaryFeedCardWidget::animateHover(qreal target) {
    if (!motion::enabled()) {
        hoverP_ = target;
        update();
        return;
    }
    hoverAnim_->stop();
    hoverAnim_->setStartValue(hoverP_);
    hoverAnim_->setEndValue(target);
    hoverAnim_->start();
}

void DiaryFeedCardWidget::enterEvent(QEnterEvent* event) {
    animateHover(1.0);
    QFrame::enterEvent(event);
}

void DiaryFeedCardWidget::leaveEvent(QEvent* event) {
    animateHover(0.0);
    QFrame::leaveEvent(event);
}

void DiaryFeedCardWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    const qreal rad = 13.0;

    const QColor baseBg = dark ? QColor(0x16, 0x1d, 0x2c) : QColor(0xff, 0xff, 0xff);
    const QColor hoverBg = dark ? QColor(0x1c, 0x26, 0x3a) : QColor(0xfb, 0xfc, 0xff);
    const QColor selBg = dark ? mixColor(QColor(0x19, 0x23, 0x36), mood_.accent, 0.16)
                              : mixColor(QColor(0xff, 0xff, 0xff), mood_.accent, 0.06);

    const QColor bg = selected_ ? selBg : mixColor(baseBg, hoverBg, hoverP_);
    const QColor baseBorder = dark ? QColor(0x28, 0x33, 0x47) : QColor(0xe6, 0xeb, 0xf3);
    const QColor border = selected_
                              ? mixColor(mood_.accent, dark ? QColor(255, 255, 255) : mood_.accent, 0.15)
                              : mixColor(baseBorder, mood_.accent, hoverP_ * 0.45);

    // 卡片底板与圆角描边
    QPainterPath clip;
    clip.addRoundedRect(r, rad, rad);
    p.fillPath(clip, bg);

    // 左侧艺术渐变书脊条（选中时自然加粗并提亮）
    p.save();
    p.setClipPath(clip);
    const qreal spineW = selected_ ? 5.0 : (3.0 + hoverP_ * 1.2);
    QLinearGradient spineGrad(r.topLeft(), r.bottomLeft());
    spineGrad.setColorAt(0.0, mood_.gradMid);
    spineGrad.setColorAt(1.0, mood_.accent);
    p.fillRect(QRectF(r.left(), r.top(), spineW, r.height()), spineGrad);
    p.restore();

    p.setPen(QPen(border, selected_ ? 1.5 : 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, rad, rad);
}

// ===========================================================================
// StarRatingBar
// ===========================================================================
StarRatingBar::StarRatingBar(QWidget* parent) : QWidget(parent) {
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    pulseAnim_ = new QVariantAnimation(this);
    pulseAnim_->setDuration(motion::kBase);
    pulseAnim_->setEasingCurve(motion::easeOut());
    connect(pulseAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        pulseP_ = v.toReal();
        update();
    });
    connect(pulseAnim_, &QVariantAnimation::finished, this, [this]() {
        pulseP_ = 0.0;
        pulseStar_ = -1;
        update();
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() { update(); });
}

void StarRatingBar::setRating(double value) {
    const double clamped = std::clamp(std::round(value * 2.0) / 2.0, 1.0, 5.0);
    if (std::fabs(clamped - rating_) < 1e-6) return;
    rating_ = clamped;
    update();
}

QSize StarRatingBar::sizeHint() const {
    return QSize(196, 34);
}

double StarRatingBar::valueAtX(qreal x) const {
    const qreal startX = 8.0;
    const qreal step = 22.0;
    const qreal rel = x - startX;
    if (rel <= 0.0) return 1.0;
    const double raw = rel / step;
    const double halfSteps = std::ceil(raw * 2.0) * 0.5;
    return std::clamp(halfSteps, 1.0, 5.0);
}

QString StarRatingBar::captionFor(double val) const {
    if (val >= 4.8) return QStringLiteral("惊艳");
    if (val >= 4.3) return QStringLiteral("推荐");
    if (val >= 3.5) return QStringLiteral("不错");
    if (val >= 2.5) return QStringLiteral("一般");
    return QStringLiteral("避坑");
}

void StarRatingBar::triggerPulse(int starIndex) {
    if (!motion::enabled()) {
        pulseP_ = 0.0;
        pulseStar_ = -1;
        update();
        return;
    }
    pulseStar_ = starIndex;
    pulseAnim_->stop();
    pulseAnim_->setStartValue(0.0);
    pulseAnim_->setEndValue(1.0);
    pulseAnim_->start();
}

void StarRatingBar::mouseMoveEvent(QMouseEvent* event) {
    hoverRating_ = valueAtX(event->position().x());
    update();
    QWidget::mouseMoveEvent(event);
}

void StarRatingBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const double next = valueAtX(event->position().x());
        rating_ = next;
        triggerPulse(static_cast<int>(std::ceil(next)) - 1);
        emit ratingChanged(rating_);
        update();
    }
    QWidget::mousePressEvent(event);
}

void StarRatingBar::leaveEvent(QEvent* event) {
    hoverRating_ = -1.0;
    update();
    QWidget::leaveEvent(event);
}

void StarRatingBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.8, 0.8, -0.8, -0.8);
    const QColor bg = dark ? QColor(0x18, 0x20, 0x30) : QColor(0xff, 0xfb, 0xf0);
    const QColor border = dark ? QColor(0x47, 0x3b, 0x24) : QColor(0xfd, 0xe6, 0x8a);
    p.setPen(QPen(border, 1.0));
    p.setBrush(bg);
    p.drawRoundedRect(r, 10.0, 10.0);

    const double shown = (hoverRating_ > 0.0) ? hoverRating_ : rating_;
    const qreal startX = 18.0;
    const qreal step = 22.0;
    const qreal cy = r.center().y();

    const QColor emptyC = dark ? QColor(0x3b, 0x45, 0x59) : QColor(0xe2, 0xd9, 0xc3);
    const QColor goldA(0xfb, 0xbf, 0x24);
    const QColor goldB(0xd9, 0x77, 0x06);

    for (int i = 0; i < 5; ++i) {
        const QPointF sc(startX + i * step, cy);
        const double fillFrac = std::clamp(shown - i, 0.0, 1.0);
        const bool isHoveredStar = (hoverRating_ > 0.0 && i == static_cast<int>(std::ceil(hoverRating_)) - 1);
        qreal scale = isHoveredStar ? 1.16 : 1.0;
        if (i == pulseStar_ && pulseP_ > 0.001 && pulseP_ < 0.999) {
            scale = 1.0 + std::sin(pulseP_ * kPi) * 0.30;
            QColor ringC(0xf5, 0x9e, 0x0b);
            ringC.setAlphaF(0.45 * (1.0 - pulseP_));
            p.setPen(QPen(ringC, 1.3));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(sc, 6.0 + pulseP_ * 9.0, 6.0 + pulseP_ * 9.0);
        }

        p.save();
        p.translate(sc);
        p.scale(scale, scale);
        const QPainterPath star = makeFivePointStarPath(QPointF(0, 0), 8.2, 3.7);
        p.setPen(Qt::NoPen);
        p.setBrush(emptyC);
        p.drawPath(star);

        if (fillFrac > 0.01) {
            p.save();
            if (fillFrac < 0.99) {
                p.setClipRect(QRectF(-10.0, -10.0, 20.0 * fillFrac, 20.0));
            }
            QLinearGradient g(0, -8.0, 0, 8.0);
            g.setColorAt(0.0, goldA);
            g.setColorAt(1.0, goldB);
            p.setBrush(g);
            p.drawPath(star);
            p.restore();
        }
        p.restore();
    }

    QFont f = font();
    f.setPixelSize(11.5);
    f.setWeight(QFont::Bold);
    p.setFont(f);
    p.setPen(dark ? QColor(0xfb, 0xbf, 0x24) : QColor(0xb4, 0x53, 0x09));
    const QString label = QStringLiteral("%1 %2").arg(shown, 0, 'f', 1).arg(captionFor(shown));
    p.drawText(QRectF(startX + 5 * step - 2.0, r.top(), r.right() - (startX + 5 * step) - 4.0, r.height()),
               Qt::AlignRight | Qt::AlignVCenter, label);
}

// ===========================================================================
// EditorialProgressBar
// ===========================================================================
EditorialProgressBar::EditorialProgressBar(double ratio, const QColor& accent, QWidget* parent)
    : QWidget(parent), ratio_(std::clamp(ratio, 0.04, 1.0)), accent_(accent) {
    setFixedHeight(7);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() { update(); });
}

void EditorialProgressBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = rect();
    const qreal rad = r.height() * 0.5;
    p.setPen(Qt::NoPen);
    p.setBrush(dark ? QColor(0x23, 0x2c, 0x3f) : QColor(0xe8, 0xed, 0xf5));
    p.drawRoundedRect(r, rad, rad);

    QRectF fillR(r.left(), r.top(), std::max(r.height(), r.width() * ratio_), r.height());
    QLinearGradient g(fillR.topLeft(), fillR.topRight());
    g.setColorAt(0.0, accent_.lighter(115));
    g.setColorAt(1.0, accent_);
    p.setBrush(g);
    p.drawRoundedRect(fillR, rad, rad);
}

}  // namespace travel::ui
