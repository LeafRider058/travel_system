// src/ui/personal_art_widgets.cpp
#include "personal_art_widgets.h"

#include <QEnterEvent>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

#include "diary_art_widgets.h"
#include "motion.h"
#include "theme.h"

namespace travel::ui {

namespace {

QColor mixCol(const QColor& a, const QColor& b, qreal t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * t,
        a.greenF() + (b.greenF() - a.greenF()) * t,
        a.blueF() + (b.blueF() - a.blueF()) * t,
        a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

}  // namespace

QPixmap makeProfileIconPixmap(ProfileIconKind kind, int sizePx, const QColor& color) {
    const int S = sizePx * 2;
    QPixmap pm(S, S);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal u = S / 24.0;
    QPen pen(color, std::max(1.8, 1.85 * u), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (kind) {
        case ProfileIconKind::Camera: {
            p.drawRoundedRect(QRectF(3.2 * u, 7.2 * u, 17.6 * u, 12.6 * u), 2.8 * u, 2.8 * u);
            QPainterPath top;
            top.moveTo(8.2 * u, 7.2 * u);
            top.lineTo(9.8 * u, 4.6 * u);
            top.lineTo(14.2 * u, 4.6 * u);
            top.lineTo(15.8 * u, 7.2 * u);
            p.drawPath(top);
            p.drawEllipse(QPointF(12.0 * u, 13.5 * u), 3.3 * u, 3.3 * u);
            break;
        }
        case ProfileIconKind::Settings: {
            p.drawEllipse(QPointF(12.0 * u, 12.0 * u), 3.1 * u, 3.1 * u);
            for (int i = 0; i < 8; ++i) {
                const qreal ang = i * 3.14159265358979323846 / 4.0;
                const QPointF p1(12.0 * u + std::cos(ang) * 6.2 * u,
                                 12.0 * u + std::sin(ang) * 6.2 * u);
                const QPointF p2(12.0 * u + std::cos(ang) * 8.6 * u,
                                 12.0 * u + std::sin(ang) * 8.6 * u);
                p.drawLine(p1, p2);
            }
            p.drawEllipse(QPointF(12.0 * u, 12.0 * u), 6.2 * u, 6.2 * u);
            break;
        }
        case ProfileIconKind::Logout: {
            QPainterPath door;
            door.moveTo(10.0 * u, 4.5 * u);
            door.lineTo(5.2 * u, 4.5 * u);
            door.lineTo(5.2 * u, 19.5 * u);
            door.lineTo(10.0 * u, 19.5 * u);
            p.drawPath(door);
            p.drawLine(QPointF(10.2 * u, 12.0 * u), QPointF(19.2 * u, 12.0 * u));
            QPainterPath arr;
            arr.moveTo(15.6 * u, 8.2 * u);
            arr.lineTo(19.4 * u, 12.0 * u);
            arr.lineTo(15.6 * u, 15.8 * u);
            p.drawPath(arr);
            break;
        }
        case ProfileIconKind::Sun: {
            p.drawEllipse(QPointF(12.0 * u, 12.0 * u), 4.0 * u, 4.0 * u);
            for (int i = 0; i < 8; ++i) {
                const qreal ang = i * 3.14159265358979323846 / 4.0;
                p.drawLine(QPointF(12.0 * u + std::cos(ang) * 6.6 * u,
                                   12.0 * u + std::sin(ang) * 6.6 * u),
                           QPointF(12.0 * u + std::cos(ang) * 9.0 * u,
                                   12.0 * u + std::sin(ang) * 9.0 * u));
            }
            break;
        }
        case ProfileIconKind::Moon: {
            QPainterPath moon;
            moon.moveTo(17.8 * u, 14.8 * u);
            moon.cubicTo(14.5 * u, 19.8 * u, 7.2 * u, 18.6 * u, 6.2 * u, 12.2 * u);
            moon.cubicTo(5.4 * u, 7.2 * u, 9.8 * u, 4.2 * u, 13.8 * u, 4.6 * u);
            moon.cubicTo(10.6 * u, 7.4 * u, 11.4 * u, 13.6 * u, 17.8 * u, 14.8 * u);
            p.drawPath(moon);
            break;
        }
        case ProfileIconKind::Monitor: {
            p.drawRoundedRect(QRectF(3.2 * u, 4.5 * u, 17.6 * u, 11.6 * u), 2.2 * u, 2.2 * u);
            p.drawLine(QPointF(12.0 * u, 16.1 * u), QPointF(12.0 * u, 19.5 * u));
            p.drawLine(QPointF(8.0 * u, 19.5 * u), QPointF(16.0 * u, 19.5 * u));
            break;
        }
        case ProfileIconKind::Tag: {
            QPainterPath tag;
            tag.moveTo(4.5 * u, 12.0 * u);
            tag.lineTo(12.0 * u, 4.5 * u);
            tag.lineTo(19.5 * u, 4.5 * u);
            tag.lineTo(19.5 * u, 12.0 * u);
            tag.lineTo(12.0 * u, 19.5 * u);
            tag.closeSubpath();
            p.drawPath(tag);
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(15.8 * u, 8.2 * u), 1.3 * u, 1.3 * u);
            break;
        }
        case ProfileIconKind::HeartFilled:
        case ProfileIconKind::HeartOutline: {
            QPainterPath heart;
            heart.moveTo(12.0 * u, 19.6 * u);
            heart.cubicTo(3.8 * u, 14.0 * u, 4.0 * u, 6.6 * u, 8.4 * u, 5.6 * u);
            heart.cubicTo(10.5 * u, 5.2 * u, 11.8 * u, 6.8 * u, 12.0 * u, 8.0 * u);
            heart.cubicTo(12.2 * u, 6.8 * u, 13.5 * u, 5.2 * u, 15.6 * u, 5.6 * u);
            heart.cubicTo(20.0 * u, 6.6 * u, 20.2 * u, 14.0 * u, 12.0 * u, 19.6 * u);
            if (kind == ProfileIconKind::HeartFilled) {
                p.setBrush(color);
                p.setPen(Qt::NoPen);
            }
            p.drawPath(heart);
            break;
        }
        case ProfileIconKind::Footprint: {
            QPainterPath pin;
            pin.moveTo(12.0 * u, 20.2 * u);
            pin.cubicTo(6.2 * u, 14.8 * u, 6.2 * u, 8.2 * u, 12.0 * u, 4.4 * u);
            pin.cubicTo(17.8 * u, 8.2 * u, 17.8 * u, 14.8 * u, 12.0 * u, 20.2 * u);
            p.drawPath(pin);
            p.drawEllipse(QPointF(12.0 * u, 10.6 * u), 2.3 * u, 2.3 * u);
            break;
        }
        case ProfileIconKind::Sparkle: {
            QPainterPath star;
            star.moveTo(12 * u, 3.4 * u);
            star.quadTo(12 * u, 12 * u, 20.6 * u, 12 * u);
            star.quadTo(12 * u, 12 * u, 12 * u, 20.6 * u);
            star.quadTo(12 * u, 12 * u, 3.4 * u, 12 * u);
            star.quadTo(12 * u, 12 * u, 12 * u, 3.4 * u);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPath(star);
            break;
        }
        case ProfileIconKind::Shield: {
            QPainterPath sh;
            sh.moveTo(12.0 * u, 3.8 * u);
            sh.lineTo(19.0 * u, 6.6 * u);
            sh.lineTo(19.0 * u, 12.2 * u);
            sh.cubicTo(19.0 * u, 16.5 * u, 15.6 * u, 19.2 * u, 12.0 * u, 20.4 * u);
            sh.cubicTo(8.4 * u, 19.2 * u, 5.0 * u, 16.5 * u, 5.0 * u, 12.2 * u);
            sh.lineTo(5.0 * u, 6.6 * u);
            sh.closeSubpath();
            p.drawPath(sh);
            QPainterPath ck;
            ck.moveTo(8.8 * u, 12.2 * u);
            ck.lineTo(11.1 * u, 14.5 * u);
            ck.lineTo(15.6 * u, 9.8 * u);
            p.drawPath(ck);
            break;
        }
        case ProfileIconKind::Lock: {
            p.drawRoundedRect(QRectF(5.4 * u, 10.6 * u, 13.2 * u, 9.2 * u), 2.4 * u, 2.4 * u);
            p.drawArc(QRectF(8.0 * u, 4.4 * u, 8.0 * u, 12.0 * u), 0, 180 * 16);
            break;
        }
        case ProfileIconKind::Eye: {
            QPainterPath eye;
            eye.moveTo(3.2 * u, 12.0 * u);
            eye.quadTo(12.0 * u, 5.2 * u, 20.8 * u, 12.0 * u);
            eye.quadTo(12.0 * u, 18.8 * u, 3.2 * u, 12.0 * u);
            p.drawPath(eye);
            p.drawEllipse(QPointF(12.0 * u, 12.0 * u), 2.6 * u, 2.6 * u);
            break;
        }
        case ProfileIconKind::EyeOff: {
            QPainterPath eye;
            eye.moveTo(3.2 * u, 12.0 * u);
            eye.quadTo(12.0 * u, 5.6 * u, 20.8 * u, 12.0 * u);
            eye.quadTo(12.0 * u, 18.4 * u, 3.2 * u, 12.0 * u);
            p.drawPath(eye);
            p.drawLine(QPointF(4.6 * u, 4.6 * u), QPointF(19.4 * u, 19.4 * u));
            break;
        }
        case ProfileIconKind::Compass: {
            p.drawEllipse(QPointF(12.0 * u, 12.0 * u), 8.2 * u, 8.2 * u);
            QPolygonF needle;
            needle << QPointF(15.6 * u, 8.4 * u) << QPointF(13.6 * u, 13.6 * u)
                   << QPointF(8.4 * u, 15.6 * u) << QPointF(10.4 * u, 10.4 * u);
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawPolygon(needle);
            break;
        }
        case ProfileIconKind::ArrowRight: {
            p.drawLine(QPointF(5.5 * u, 12.0 * u), QPointF(18.5 * u, 12.0 * u));
            QPainterPath arr;
            arr.moveTo(13.4 * u, 7.0 * u);
            arr.lineTo(18.6 * u, 12.0 * u);
            arr.lineTo(13.4 * u, 17.0 * u);
            p.drawPath(arr);
            break;
        }
        case ProfileIconKind::Back: {
            p.drawLine(QPointF(18.5 * u, 12.0 * u), QPointF(5.5 * u, 12.0 * u));
            QPainterPath arr;
            arr.moveTo(10.6 * u, 7.0 * u);
            arr.lineTo(5.4 * u, 12.0 * u);
            arr.lineTo(10.6 * u, 17.0 * u);
            p.drawPath(arr);
            break;
        }
        case ProfileIconKind::Check: {
            QPainterPath ck;
            ck.moveTo(5.2 * u, 12.4 * u);
            ck.lineTo(10.0 * u, 17.2 * u);
            ck.lineTo(19.0 * u, 7.2 * u);
            p.drawPath(ck);
            break;
        }
        case ProfileIconKind::Close: {
            p.drawLine(QPointF(6.5 * u, 6.5 * u), QPointF(17.5 * u, 17.5 * u));
            p.drawLine(QPointF(17.5 * u, 6.5 * u), QPointF(6.5 * u, 17.5 * u));
            break;
        }
        case ProfileIconKind::Folder: {
            QPainterPath f;
            f.moveTo(3.5 * u, 7.0 * u);
            f.lineTo(9.4 * u, 7.0 * u);
            f.lineTo(11.4 * u, 9.2 * u);
            f.lineTo(20.5 * u, 9.2 * u);
            f.lineTo(20.5 * u, 18.6 * u);
            f.lineTo(3.5 * u, 18.6 * u);
            f.closeSubpath();
            p.drawPath(f);
            break;
        }
        case ProfileIconKind::Copy: {
            p.drawRoundedRect(QRectF(8.5 * u, 8.5 * u, 11.0 * u, 11.0 * u), 2.0 * u, 2.0 * u);
            QPainterPath back;
            back.moveTo(15.5 * u, 8.5 * u);
            back.lineTo(15.5 * u, 5.2 * u);
            back.lineTo(5.2 * u, 5.2 * u);
            back.lineTo(5.2 * u, 15.5 * u);
            back.lineTo(8.5 * u, 15.5 * u);
            p.drawPath(back);
            break;
        }
        case ProfileIconKind::Key: {
            p.drawEllipse(QPointF(8.6 * u, 11.4 * u), 4.0 * u, 4.0 * u);
            p.drawLine(QPointF(12.2 * u, 13.4 * u), QPointF(19.6 * u, 13.4 * u));
            p.drawLine(QPointF(17.0 * u, 13.4 * u), QPointF(17.0 * u, 16.8 * u));
            p.drawLine(QPointF(19.6 * u, 13.4 * u), QPointF(19.6 * u, 16.0 * u));
            break;
        }
        case ProfileIconKind::Refresh: {
            p.drawArc(QRectF(4.6 * u, 4.6 * u, 14.8 * u, 14.8 * u), 40 * 16, 275 * 16);
            QPainterPath arr;
            arr.moveTo(19.6 * u, 4.6 * u);
            arr.lineTo(19.6 * u, 9.6 * u);
            arr.lineTo(14.6 * u, 9.6 * u);
            p.drawPath(arr);
            break;
        }
        case ProfileIconKind::Users: {
            p.drawEllipse(QPointF(9.6 * u, 8.4 * u), 3.3 * u, 3.3 * u);
            QPainterPath b1;
            b1.moveTo(3.8 * u, 19.0 * u);
            b1.cubicTo(3.8 * u, 14.8 * u, 15.4 * u, 14.8 * u, 15.4 * u, 19.0 * u);
            p.drawPath(b1);
            p.drawEllipse(QPointF(16.6 * u, 9.2 * u), 2.4 * u, 2.4 * u);
            QPainterPath b2;
            b2.moveTo(15.2 * u, 14.6 * u);
            b2.cubicTo(18.4 * u, 14.6 * u, 20.4 * u, 16.4 * u, 20.4 * u, 19.0 * u);
            p.drawPath(b2);
            break;
        }
        case ProfileIconKind::Diary: {
            p.drawRoundedRect(QRectF(5.0 * u, 4.2 * u, 14.0 * u, 15.6 * u), 2.4 * u, 2.4 * u);
            p.drawLine(QPointF(8.6 * u, 8.8 * u), QPointF(15.6 * u, 8.8 * u));
            p.drawLine(QPointF(8.6 * u, 12.2 * u), QPointF(15.6 * u, 12.2 * u));
            p.drawLine(QPointF(8.6 * u, 15.6 * u), QPointF(13.0 * u, 15.6 * u));
            break;
        }
        case ProfileIconKind::Plus: {
            p.drawLine(QPointF(12.0 * u, 5.5 * u), QPointF(12.0 * u, 18.5 * u));
            p.drawLine(QPointF(5.5 * u, 12.0 * u), QPointF(18.5 * u, 12.0 * u));
            break;
        }
    }

    p.end();
    pm.setDevicePixelRatio(2.0);
    return pm;
}

// ---------------------------------------------------------------------------
// 1. ProfileHeroBanner
// ---------------------------------------------------------------------------
ProfileHeroBanner::ProfileHeroBanner(QWidget* parent) : QWidget(parent) {
    setFixedHeight(114);
    ThemeManager::instance().markDarkScope(this);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(24, 16, 22, 16);
    row->setSpacing(18);

    // 圆形头像 + 右下角相机编辑角标
    auto* avatarHost = new QWidget(this);
    avatarHost->setFixedSize(82, 82);

    avatarBtn_ = new QPushButton(avatarHost);
    avatarBtn_->setGeometry(0, 0, 80, 80);
    avatarBtn_->setCursor(Qt::PointingHandCursor);
    avatarBtn_->setToolTip(QStringLiteral("点击更换个人头像"));
    avatarBtn_->setFlat(true);
    avatarBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { border:2.5px solid rgba(255,255,255,0.45); border-radius:40px; "
        "background:rgba(255,255,255,0.08); padding:0px; }"
        "QPushButton:hover { border-color:rgba(255,255,255,0.92); background:rgba(255,255,255,0.16); }"));
    connect(avatarBtn_, &QPushButton::clicked, this, &ProfileHeroBanner::changeAvatarClicked);

    cameraBadge_ = new QLabel(avatarHost);
    cameraBadge_->setFixedSize(26, 26);
    cameraBadge_->move(55, 54);
    cameraBadge_->setAlignment(Qt::AlignCenter);
    cameraBadge_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    cameraBadge_->setPixmap(makeProfileIconPixmap(ProfileIconKind::Camera, 13, Qt::white));
    cameraBadge_->setStyleSheet(QStringLiteral(
        "QLabel { background:#2563EB; border:2px solid #0F172A; border-radius:13px; }"));

    row->addWidget(avatarHost, 0, Qt::AlignVCenter);

    // 身份信息主列
    auto* infoCol = new QVBoxLayout();
    infoCol->setSpacing(6);

    auto* topLine = new QHBoxLayout();
    topLine->setSpacing(9);

    nameLabel_ = new QLabel(QString(), this);
    nameLabel_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    nameLabel_->setStyleSheet(QStringLiteral(
        "color:#FFFFFF; font-size:22px; font-weight:800; letter-spacing:0.3px; "
        "background:transparent; border:none;"));

    roleBadge_ = new QLabel(this);
    roleBadge_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    rankBadge_ = new QLabel(this);
    rankBadge_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    rankBadge_->setStyleSheet(QStringLiteral(
        "background:rgba(251,191,36,0.22); color:#FDE68A; border:1px solid rgba(252,211,77,0.42);"
        "border-radius:10px; padding:2px 10px; font-size:11px; font-weight:700;"));

    syncBadge_ = new QLabel(this);
    syncBadge_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    topLine->addWidget(nameLabel_);
    topLine->addWidget(roleBadge_);
    topLine->addWidget(rankBadge_);
    topLine->addWidget(syncBadge_);
    topLine->addStretch(1);

    auto* subLine = new QHBoxLayout();
    subLine->setSpacing(10);

    metaLabel_ = new QLabel(this);
    metaLabel_->setStyleSheet(QStringLiteral(
        "color:rgba(226,238,252,0.88); font-size:12.5px; background:transparent; border:none;"));

    resetAvatarBtn_ = new QPushButton(QStringLiteral("恢复默认头像"), this);
    resetAvatarBtn_->setCursor(Qt::PointingHandCursor);
    resetAvatarBtn_->setVisible(false);
    resetAvatarBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.12); color:#E2E8F0; "
        "border:1px solid rgba(255,255,255,0.22); border-radius:9px; "
        "padding:2px 9px; font-size:11px; font-weight:600; }"
        "QPushButton:hover { background:rgba(255,255,255,0.24); color:#FFFFFF; }"));
    connect(resetAvatarBtn_, &QPushButton::clicked, this, &ProfileHeroBanner::resetAvatarClicked);

    avatarTip_ = new QLabel(this);
    avatarTip_->setStyleSheet(QStringLiteral(
        "color:#6EE7B7; font-size:11.5px; font-weight:700; background:transparent; border:none;"));
    avatarTip_->setVisible(false);

    subLine->addWidget(metaLabel_);
    subLine->addWidget(resetAvatarBtn_);
    subLine->addWidget(avatarTip_);
    subLine->addStretch(1);

    infoCol->addStretch(1);
    infoCol->addLayout(topLine);
    infoCol->addLayout(subLine);
    infoCol->addStretch(1);
    row->addLayout(infoCol, 1);

    // 右侧快捷操作组（深浅主题快切 + 偏好设置 + 退出登录）
    auto* actionsRow = new QHBoxLayout();
    actionsRow->setSpacing(8);

    auto makeGlass = [this](const QString& text, ProfileIconKind icon, bool danger = false) {
        auto* b = new QPushButton(text, this);
        b->setCursor(Qt::PointingHandCursor);
        b->setFixedHeight(36);
        b->setIcon(QIcon(makeProfileIconPixmap(icon, 15, danger ? QColor("#FECDD3") : Qt::white)));
        b->setIconSize(QSize(15, 15));
        if (danger) {
            b->setStyleSheet(QStringLiteral(
                "QPushButton { background:rgba(244,63,94,0.20); color:#FFE4E6; "
                "border:1px solid rgba(253,164,175,0.38); border-radius:10px; "
                "padding:0px 13px; font-size:12px; font-weight:700; }"
                "QPushButton:hover { background:rgba(244,63,94,0.34); color:#FFFFFF; }"));
        } else {
            b->setStyleSheet(QStringLiteral(
                "QPushButton { background:rgba(255,255,255,0.14); color:#FFFFFF; "
                "border:1px solid rgba(255,255,255,0.26); border-radius:10px; "
                "padding:0px 13px; font-size:12px; font-weight:700; }"
                "QPushButton:hover { background:rgba(255,255,255,0.25); border-color:rgba(255,255,255,0.46); }"));
        }
        return b;
    };

    themeQuickBtn_ = makeGlass(QStringLiteral("深色模式"), ProfileIconKind::Moon);
    themeQuickBtn_->setToolTip(QStringLiteral("一键切换浅色 / 深色界面主题"));
    connect(themeQuickBtn_, &QPushButton::clicked, this, &ProfileHeroBanner::toggleThemeClicked);

    settingsBtn_ = makeGlass(QStringLiteral("偏好设置"), ProfileIconKind::Settings);
    connect(settingsBtn_, &QPushButton::clicked, this, &ProfileHeroBanner::settingsClicked);

    logoutBtn_ = makeGlass(QStringLiteral("退出登录"), ProfileIconKind::Logout, true);
    connect(logoutBtn_, &QPushButton::clicked, this, &ProfileHeroBanner::logoutClicked);

    actionsRow->addWidget(themeQuickBtn_);
    actionsRow->addWidget(settingsBtn_);
    actionsRow->addWidget(logoutBtn_);
    row->addLayout(actionsRow);

    syncThemeToggleButton();
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() {
        syncThemeToggleButton();
        update();
    });
}

void ProfileHeroBanner::syncThemeToggleButton() {
    if (!themeQuickBtn_) return;
    const bool dark = ThemeManager::instance().isDark();
    themeQuickBtn_->setText(dark ? QStringLiteral("浅色模式") : QStringLiteral("深色模式"));
    themeQuickBtn_->setIcon(QIcon(makeProfileIconPixmap(
        dark ? ProfileIconKind::Sun : ProfileIconKind::Moon, 15,
        dark ? QColor("#FDE68A") : QColor("#E0F2FE"))));
}

void ProfileHeroBanner::setUserData(const QPixmap& avatar,
                                    bool hasCustomAvatar,
                                    const QString& name,
                                    int uid,
                                    bool isAdmin,
                                    const QString& rankText,
                                    const QString& metaLine,
                                    bool isRemote) {
    avatarBtn_->setIcon(QIcon(avatar));
    avatarBtn_->setIconSize(QSize(76, 76));
    resetAvatarBtn_->setVisible(hasCustomAvatar);
    const QFontMetrics nfm(nameLabel_->font());
    nameLabel_->setText(nfm.elidedText(name, Qt::ElideRight, 260));
    nameLabel_->setToolTip(name);

    roleBadge_->setText(isAdmin ? QStringLiteral("管理员") : QStringLiteral("旅友"));
    roleBadge_->setStyleSheet(
        isAdmin
            ? QStringLiteral(
                  "background:rgba(139,92,246,0.34); color:#F3E8FF; "
                  "border:1px solid rgba(216,180,254,0.52); border-radius:10px; "
                  "padding:2px 10px; font-size:11px; font-weight:700;")
            : QStringLiteral(
                  "background:rgba(255,255,255,0.16); color:#F1F5F9; "
                  "border:1px solid rgba(255,255,255,0.28); border-radius:10px; "
                  "padding:2px 10px; font-size:11px; font-weight:700;"));

    rankBadge_->setText(rankText);

    syncBadge_->setText(isRemote ? QStringLiteral("● 云端同步") : QStringLiteral("○ 本机模式"));
    syncBadge_->setStyleSheet(
        isRemote
            ? QStringLiteral(
                  "background:rgba(16,185,129,0.22); color:#6EE7B7; "
                  "border:1px solid rgba(110,231,183,0.42); border-radius:10px; "
                  "padding:2px 9px; font-size:11px; font-weight:700;")
            : QStringLiteral(
                  "background:rgba(148,163,184,0.22); color:#E2E8F0; "
                  "border:1px solid rgba(203,213,225,0.36); border-radius:10px; "
                  "padding:2px 9px; font-size:11px; font-weight:700;"));

    Q_UNUSED(uid);
    metaLabel_->setText(metaLine);
}

void ProfileHeroBanner::setAvatarFeedback(const QString& text) {
    avatarTip_->setText(text);
    avatarTip_->setVisible(!text.isEmpty());
}

void ProfileHeroBanner::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

    QPainterPath clip;
    clip.addRoundedRect(r, 16, 16);
    p.setClipPath(clip);

    QLinearGradient bg(r.topLeft(), r.bottomRight());
    if (dark) {
        bg.setColorAt(0.0, QColor("#0B1120"));
        bg.setColorAt(0.5, QColor("#1E1B4B"));
        bg.setColorAt(1.0, QColor("#0C4A6E"));
    } else {
        bg.setColorAt(0.0, QColor("#0F172A"));
        bg.setColorAt(0.46, QColor("#1E3A8A"));
        bg.setColorAt(1.0, QColor("#0284C7"));
    }
    p.fillRect(r, bg);

    // 柔和极光光晕
    QRadialGradient glow(r.width() * 0.72, r.height() * 0.16, r.width() * 0.38);
    glow.setColorAt(0.0, QColor(96, 165, 250, 74));
    glow.setColorAt(1.0, QColor(96, 165, 250, 0));
    p.fillRect(r, glow);

    QRadialGradient glow2(r.width() * 0.22, r.height() * 0.95, r.width() * 0.28);
    glow2.setColorAt(0.0, QColor(139, 92, 246, 56));
    glow2.setColorAt(1.0, QColor(139, 92, 246, 0));
    p.fillRect(r, glow2);

    // 远山柔雾轮廓
    QPainterPath m1;
    m1.moveTo(r.width() * 0.42, r.height());
    m1.cubicTo(r.width() * 0.54, r.height() * 0.52, r.width() * 0.66, r.height() * 0.84,
               r.width() * 0.78, r.height() * 0.44);
    m1.cubicTo(r.width() * 0.86, r.height() * 0.26, r.width() * 0.94, r.height() * 0.62,
               r.width(), r.height() * 0.48);
    m1.lineTo(r.width(), r.height());
    m1.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 18));
    p.drawPath(m1);

    // 罗盘同心细弧装饰
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(255, 255, 255, 24), 1.0));
    p.drawEllipse(QPointF(r.width() * 0.86, r.height() * 0.22), 54, 54);
    p.setPen(QPen(QColor(255, 255, 255, 16), 1.0, Qt::DashLine));
    p.drawEllipse(QPointF(r.width() * 0.86, r.height() * 0.22), 82, 82);

    p.setClipping(false);
    p.setPen(QPen(QColor(255, 255, 255, dark ? 24 : 34), 1.0));
    p.drawRoundedRect(r, 16, 16);
}

// ---------------------------------------------------------------------------
// 2. ProfileStatTile
// ---------------------------------------------------------------------------
ProfileStatTile::ProfileStatTile(ProfileIconKind iconKind,
                                 const QString& title,
                                 const QColor& accent,
                                 QWidget* parent)
    : QFrame(parent), accent_(accent) {
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(74);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    hoverAnim_ = new QVariantAnimation(this);
    hoverAnim_->setDuration(motion::kFast);
    hoverAnim_->setEasingCurve(motion::easeOut());
    connect(hoverAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        hoverP_ = v.toReal();
        update();
    });

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(14, 11, 14, 11);
    row->setSpacing(12);

    auto* iconBadge = new QLabel(this);
    iconBadge->setFixedSize(40, 40);
    iconBadge->setAlignment(Qt::AlignCenter);
    iconBadge->setPixmap(makeProfileIconPixmap(iconKind, 19, accent));
    ThemeManager::instance().setSheet(
        iconBadge,
        QStringLiteral("QLabel { background:rgba(%1,%2,%3,0.13); border-radius:12px; }")
            .arg(accent.red())
            .arg(accent.green())
            .arg(accent.blue()));

    auto* textCol = new QVBoxLayout();
    textCol->setSpacing(2);

    auto* valRow = new QHBoxLayout();
    valRow->setSpacing(6);
    valueLabel_ = new QLabel(QStringLiteral("0"), this);
    ThemeManager::instance().setSheet(
        valueLabel_, QStringLiteral("QLabel { color:#0F172A; font-size:20px; font-weight:800; "
                                    "background:transparent; border:none; }"));
    subLabel_ = new QLabel(this);
    ThemeManager::instance().setSheet(
        subLabel_, QStringLiteral("QLabel { color:#64748B; font-size:11px; font-weight:600; "
                                  "background:transparent; border:none; }"));
    valRow->addWidget(valueLabel_);
    valRow->addWidget(subLabel_);
    valRow->addStretch(1);

    auto* cap = new QLabel(title, this);
    ThemeManager::instance().setSheet(
        cap, QStringLiteral("QLabel { color:#64748B; font-size:12px; font-weight:600; "
                            "background:transparent; border:none; }"));

    textCol->addLayout(valRow);
    textCol->addWidget(cap);

    auto* arrow = new QLabel(this);
    arrow->setPixmap(makeProfileIconPixmap(ProfileIconKind::ArrowRight, 14, QColor("#94A3B8")));

    row->addWidget(iconBadge);
    row->addLayout(textCol, 1);
    row->addWidget(arrow, 0, Qt::AlignVCenter);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void ProfileStatTile::setValue(const QString& value, const QString& subHint) {
    if (valueLabel_) valueLabel_->setText(value);
    if (subLabel_) {
        subLabel_->setText(subHint);
        subLabel_->setVisible(!subHint.isEmpty());
    }
}

void ProfileStatTile::animateHover(qreal target) {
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

void ProfileStatTile::enterEvent(QEnterEvent* event) {
    animateHover(1.0);
    QFrame::enterEvent(event);
}

void ProfileStatTile::leaveEvent(QEvent* event) {
    animateHover(0.0);
    QFrame::leaveEvent(event);
}

void ProfileStatTile::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit clicked();
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void ProfileStatTile::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor bg = mixCol(dark ? QColor("#111C31") : QColor("#FFFFFF"),
                             dark ? QColor("#172542") : QColor("#F8FAFC"), hoverP_);
    const QColor bd = mixCol(dark ? QColor("#1E293B") : QColor("#E2E8F0"), accent_, hoverP_ * 0.72);

    p.setBrush(bg);
    p.setPen(QPen(bd, 1.0 + hoverP_ * 0.4));
    p.drawRoundedRect(r, 14, 14);
}

// ---------------------------------------------------------------------------
// 3. ProfileTabBar
// ---------------------------------------------------------------------------
ProfileTabBar::ProfileTabBar(const QVector<TabSpec>& tabs, QWidget* parent)
    : QWidget(parent), tabs_(tabs) {
    setFixedHeight(42);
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

QSize ProfileTabBar::sizeHint() const {
    return QSize(std::max(540, static_cast<int>(tabs_.size()) * 124), 42);
}

void ProfileTabBar::setCurrentIndex(int index, bool animate) {
    if (tabs_.isEmpty()) return;
    index = std::clamp(index, 0, static_cast<int>(tabs_.size()) - 1);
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

void ProfileTabBar::setBadgeCount(int index, int count) {
    if (index < 0 || index >= tabs_.size()) return;
    if (tabs_[index].badgeCount == count) return;
    tabs_[index].badgeCount = count;
    update();
}

QRectF ProfileTabBar::tabRect(int idx) const {
    const qreal pad = 4.0;
    const int n = std::max(1, static_cast<int>(tabs_.size()));
    const qreal w = (width() - pad * 2.0) / n;
    return QRectF(pad + idx * w, pad, w, height() - pad * 2.0);
}

void ProfileTabBar::paintEvent(QPaintEvent*) {
    if (tabs_.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

    p.setBrush(dark ? QColor("#0F172A") : QColor("#E2E8F0"));
    p.setPen(QPen(dark ? QColor("#1E293B") : QColor("#CBD5E1"), 1.0));
    p.drawRoundedRect(r, 13, 13);

    const qreal pad = 4.0;
    const qreal segW = (width() - pad * 2.0) / tabs_.size();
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

    QFont f = font();
    f.setPixelSize(12.5);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    const QFontMetrics fm(f);

    for (int i = 0; i < tabs_.size(); ++i) {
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

        const int icoS = 15;
        const int textW = fm.horizontalAdvance(tabs_[i].title);
        QString badgeTxt;
        int badgeW = 0;
        if (tabs_[i].badgeCount > 0) {
            badgeTxt = tabs_[i].badgeCount > 99 ? QStringLiteral("99+")
                                                : QString::number(tabs_[i].badgeCount);
            QFont bf = f;
            bf.setPixelSize(10);
            bf.setBold(true);
            badgeW = std::max(18, QFontMetrics(bf).horizontalAdvance(badgeTxt) + 9);
        }
        const int totalW = icoS + 5 + textW + (badgeW > 0 ? 5 + badgeW : 0);
        qreal x = tr.center().x() - totalW * 0.5;
        const qreal cy = tr.center().y();

        p.drawPixmap(QPointF(x, cy - icoS * 0.5),
                     makeProfileIconPixmap(tabs_[i].icon, icoS, fg));
        x += icoS + 5;

        p.setPen(fg);
        p.drawText(QRectF(x, tr.top(), textW + 2, tr.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   tabs_[i].title);
        x += textW + 5;

        if (!badgeTxt.isEmpty()) {
            const QRectF br(x, cy - 8.5, badgeW, 17.0);
            p.setPen(Qt::NoPen);
            p.setBrush(active ? (dark ? QColor(255, 255, 255, 42) : QColor("#DBEAFE"))
                              : (dark ? QColor("#1E293B") : QColor("#CBD5E1")));
            p.drawRoundedRect(br, 8.5, 8.5);
            QFont bf = f;
            bf.setPixelSize(10);
            bf.setBold(true);
            p.setFont(bf);
            p.setPen(active ? (dark ? Qt::white : QColor("#1D4ED8"))
                            : (dark ? QColor("#94A3B8") : QColor("#475569")));
            p.drawText(br, Qt::AlignCenter, badgeTxt);
            p.setFont(f);
        }
    }
}

void ProfileTabBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !tabs_.isEmpty()) {
        const int idx = static_cast<int>((event->position().x() / std::max(1, width())) * tabs_.size());
        setCurrentIndex(idx, true);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ProfileTabBar::mouseMoveEvent(QMouseEvent* event) {
    if (!tabs_.isEmpty()) {
        const int idx = std::clamp(
            static_cast<int>((event->position().x() / std::max(1, width())) * tabs_.size()), 0,
            static_cast<int>(tabs_.size()) - 1);
        if (idx != hoverIndex_) {
            hoverIndex_ = idx;
            update();
        }
    }
    QWidget::mouseMoveEvent(event);
}

void ProfileTabBar::leaveEvent(QEvent* event) {
    hoverIndex_ = -1;
    update();
    QWidget::leaveEvent(event);
}

// ---------------------------------------------------------------------------
// 4. SpotRecordCard
// ---------------------------------------------------------------------------
SpotRecordCard::SpotRecordCard(const Data& data, QWidget* parent) : QFrame(parent), data_(data) {
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(112);
    setMaximumHeight(124);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    hoverAnim_ = new QVariantAnimation(this);
    hoverAnim_->setDuration(motion::kFast);
    hoverAnim_->setEasingCurve(motion::easeOut());
    connect(hoverAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        hoverP_ = v.toReal();
        update();
    });

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 11);
    root->setSpacing(7);

    // 顶行：序号/图标 + 景点名 + 评分胶囊
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(8);

    if (data.orderNum > 0) {
        auto* num = new QLabel(QStringLiteral("#%1").arg(data.orderNum), this);
        num->setFixedHeight(20);
        num->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            num, QStringLiteral("QLabel { background:#ECFDF5; color:#047857; "
                                "border:1px solid #A7F3D0; border-radius:10px; "
                                "padding:0px 7px; font-size:10.5px; font-weight:800; }"));
        topRow->addWidget(num);
    } else {
        auto* ico = new QLabel(this);
        ico->setPixmap(makeProfileIconPixmap(ProfileIconKind::HeartFilled, 16, QColor("#F43F5E")));
        topRow->addWidget(ico);
    }

    auto* nameLbl = new ElidedLabel(data.name, this);
    ThemeManager::instance().setSheet(
        nameLbl, QStringLiteral("QLabel { color:#0F172A; font-size:14.5px; font-weight:800; "
                                "background:transparent; border:none; }"));
    topRow->addWidget(nameLbl, 1);

    if (data.rating > 0.0) {
        auto* rate = new QLabel(QStringLiteral("★ %1").arg(data.rating, 0, 'f', 1), this);
        ThemeManager::instance().setSheet(
            rate, QStringLiteral("QLabel { background:#FFFBEB; color:#B45309; "
                                 "border:1px solid #FDE68A; border-radius:9px; "
                                 "padding:1px 8px; font-size:11px; font-weight:700; }"));
        topRow->addWidget(rate);
    }
    root->addLayout(topRow);

    // 中行：地区 + 分类标签
    auto* midRow = new QHBoxLayout();
    midRow->setSpacing(6);
    if (!data.region.isEmpty()) {
        auto* reg = new ElidedLabel(data.region, this);
        ThemeManager::instance().setSheet(
            reg, QStringLiteral("QLabel { color:#64748B; font-size:11.5px; font-weight:600; "
                                "background:transparent; border:none; }"));
        midRow->addWidget(reg);
    }
    if (!data.category.isEmpty()) {
        auto* cat = new QLabel(data.category, this);
        cat->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        ThemeManager::instance().setSheet(
            cat, QStringLiteral("QLabel { background:#EFF6FF; color:#1D4ED8; "
                                "border:1px solid #DBEAFE; border-radius:8px; "
                                "padding:1px 8px; font-size:10.5px; font-weight:700; }"));
        midRow->addWidget(cat);
    }
    const int maxTags = std::min<int>(data.tags.size(), 2);
    for (int i = 0; i < maxTags; ++i) {
        if (data.tags[i].trimmed().isEmpty()) continue;
        auto* tg = new QLabel(QStringLiteral("# %1").arg(data.tags[i].trimmed()), this);
        tg->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        ThemeManager::instance().setSheet(
            tg, QStringLiteral("QLabel { background:#F1F5F9; color:#475569; "
                               "border-radius:8px; padding:1px 7px; font-size:10.5px; }"));
        midRow->addWidget(tg);
    }
    midRow->addStretch(1);
    root->addLayout(midRow);

    // 底行：一键收藏/取消收藏 + 前往查看
    auto* botRow = new QHBoxLayout();
    botRow->setSpacing(8);
    botRow->addStretch(1);

    if (data.poiUid >= 0) {
        auto* favBtn = new QPushButton(
            data.isFavorite ? QStringLiteral("已收藏") : QStringLiteral("收藏"), this);
        favBtn->setCursor(Qt::PointingHandCursor);
        favBtn->setFixedHeight(26);
        favBtn->setIcon(QIcon(makeProfileIconPixmap(
            data.isFavorite ? ProfileIconKind::HeartFilled : ProfileIconKind::HeartOutline, 13,
            data.isFavorite ? QColor("#E11D48") : QColor("#64748B"))));
        favBtn->setIconSize(QSize(13, 13));
        ThemeManager::instance().setSheet(
            favBtn,
            data.isFavorite
                ? QStringLiteral(
                      "QPushButton { background:#FFF1F2; color:#E11D48; border:1px solid #FECDD3; "
                      "border-radius:13px; min-height:24px; max-height:26px; padding:0px 10px; "
                      "font-size:11px; font-weight:700; }"
                      "QPushButton:hover { background:#FFE4E6; }")
                : QStringLiteral(
                      "QPushButton { background:#F8FAFC; color:#475569; border:1px solid #E2E8F0; "
                      "border-radius:13px; min-height:24px; max-height:26px; padding:0px 10px; "
                      "font-size:11px; font-weight:700; }"
                      "QPushButton:hover { background:#FFF1F2; color:#E11D48; border-color:#FECDD3; }"));
        connect(favBtn, &QPushButton::clicked, this,
                [this]() { emit toggleFavoriteClicked(data_.poiUid); });
        botRow->addWidget(favBtn);
    }

    auto* openBtn = new QPushButton(QStringLiteral("查看详情"), this);
    openBtn->setCursor(Qt::PointingHandCursor);
    openBtn->setFixedHeight(26);
    openBtn->setIcon(QIcon(makeProfileIconPixmap(ProfileIconKind::ArrowRight, 12, QColor("#1D4ED8"))));
    openBtn->setIconSize(QSize(12, 12));
    ThemeManager::instance().setSheet(
        openBtn, QStringLiteral(
                     "QPushButton { background:#EFF6FF; color:#1D4ED8; border:1px solid #BFDBFE; "
                     "border-radius:13px; min-height:24px; max-height:26px; padding:0px 11px; "
                     "font-size:11px; font-weight:700; }"
                     "QPushButton:hover { background:#DBEAFE; border-color:#60A5FA; }"));
    connect(openBtn, &QPushButton::clicked, this, [this]() { emit openSpotClicked(data_.name); });
    botRow->addWidget(openBtn);
    root->addLayout(botRow);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void SpotRecordCard::animateHover(qreal target) {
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

void SpotRecordCard::enterEvent(QEnterEvent* event) {
    animateHover(1.0);
    QFrame::enterEvent(event);
}

void SpotRecordCard::leaveEvent(QEvent* event) {
    animateHover(0.0);
    QFrame::leaveEvent(event);
}

void SpotRecordCard::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit openSpotClicked(data_.name);
        event->accept();
        return;
    }
    QFrame::mouseDoubleClickEvent(event);
}

void SpotRecordCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor bg = mixCol(dark ? QColor("#111C31") : QColor("#FFFFFF"),
                             dark ? QColor("#16233D") : QColor("#F8FAFC"), hoverP_);
    const QColor bd = mixCol(dark ? QColor("#1E293B") : QColor("#E2E8F0"),
                             dark ? QColor("#3B82F6") : QColor("#93C5FD"), hoverP_);
    p.setBrush(bg);
    p.setPen(QPen(bd, 1.0 + hoverP_ * 0.35));
    p.drawRoundedRect(r, 13, 13);
}

// ---------------------------------------------------------------------------
// 5. ThemeChoiceCard
// ---------------------------------------------------------------------------
ThemeChoiceCard::ThemeChoiceCard(PreviewKind kind,
                                 const QString& title,
                                 const QString& subtitle,
                                 QWidget* parent)
    : QFrame(parent), kind_(kind), title_(title), subtitle_(subtitle) {
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void ThemeChoiceCard::setSelected(bool selected) {
    if (selected_ == selected) return;
    selected_ = selected;
    update();
}

void ThemeChoiceCard::enterEvent(QEnterEvent* event) {
    hovered_ = true;
    update();
    QFrame::enterEvent(event);
}

void ThemeChoiceCard::leaveEvent(QEvent* event) {
    hovered_ = false;
    update();
    QFrame::leaveEvent(event);
}

void ThemeChoiceCard::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit clicked();
        event->accept();
        return;
    }
    QFrame::mousePressEvent(event);
}

void ThemeChoiceCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QRectF r = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);

    const QColor bg = selected_ ? (dark ? QColor("#172554") : QColor("#EFF6FF"))
                                : (hovered_ ? (dark ? QColor("#16233D") : QColor("#F8FAFC"))
                                            : (dark ? QColor("#0F172A") : QColor("#FFFFFF")));
    const QColor bd = selected_ ? QColor("#2563EB")
                                : (hovered_ ? (dark ? QColor("#3B82F6") : QColor("#93C5FD"))
                                            : (dark ? QColor("#1E293B") : QColor("#E2E8F0")));
    p.setBrush(bg);
    p.setPen(QPen(bd, selected_ ? 1.8 : 1.0));
    p.drawRoundedRect(r, 12, 12);

    // 上半部微型窗口预览示意图
    const QRectF prev(r.left() + 10, r.top() + 9, r.width() - 20, 42);
    QPainterPath clip;
    clip.addRoundedRect(prev, 7, 7);
    p.save();
    p.setClipPath(clip);

    auto drawHalf = [&](const QRectF& box, bool darkHalf) {
        p.fillRect(box, darkHalf ? QColor("#0B1120") : QColor("#F1F5F9"));
        // 左侧微侧栏
        p.fillRect(QRectF(box.left(), box.top(), 18, box.height()),
                   darkHalf ? QColor("#060B17") : QColor("#0F172A"));
        // 卡片示意块
        p.setPen(Qt::NoPen);
        p.setBrush(darkHalf ? QColor("#1E293B") : QColor("#FFFFFF"));
        p.drawRoundedRect(QRectF(box.left() + 24, box.top() + 7, box.width() - 32, 11), 3, 3);
        p.setBrush(darkHalf ? QColor("#2563EB") : QColor("#3B82F6"));
        p.drawRoundedRect(QRectF(box.left() + 24, box.top() + 23, 28, 10), 3, 3);
        p.setBrush(darkHalf ? QColor("#334155") : QColor("#CBD5E1"));
        p.drawRoundedRect(QRectF(box.left() + 56, box.top() + 23, box.width() - 64, 10), 3, 3);
    };

    if (kind_ == PreviewKind::Light) {
        drawHalf(prev, false);
    } else if (kind_ == PreviewKind::Dark) {
        drawHalf(prev, true);
    } else {
        drawHalf(prev, false);
        QPainterPath rightClip;
        rightClip.addRect(QRectF(prev.center().x(), prev.top(), prev.width() * 0.5 + 1, prev.height()));
        p.setClipPath(rightClip, Qt::IntersectClip);
        drawHalf(prev, true);
    }
    p.restore();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(dark ? QColor("#334155") : QColor("#CBD5E1"), 0.8));
    p.drawRoundedRect(prev, 7, 7);

    // 底部标题与选中勾选圈
    QFont tf = font();
    tf.setPixelSize(12);
    tf.setBold(true);
    p.setFont(tf);
    p.setPen(selected_ ? (dark ? QColor("#93C5FD") : QColor("#1D4ED8"))
                       : (dark ? QColor("#E2E8F0") : QColor("#0F172A")));
    p.drawText(QRectF(r.left() + 11, prev.bottom() + 5, r.width() - 34, 18),
               Qt::AlignVCenter | Qt::AlignLeft, title_);

    QFont sf = font();
    sf.setPixelSize(10);
    p.setFont(sf);
    p.setPen(dark ? QColor("#94A3B8") : QColor("#64748B"));
    p.drawText(QRectF(r.left() + 11, prev.bottom() + 21, r.width() - 22, 15),
               Qt::AlignVCenter | Qt::AlignLeft, subtitle_);

    if (selected_) {
        const QRectF ck(r.right() - 24, prev.bottom() + 6, 16, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#2563EB"));
        p.drawEllipse(ck);
        p.drawPixmap(QPointF(ck.left() + 3, ck.top() + 3),
                     makeProfileIconPixmap(ProfileIconKind::Check, 10, Qt::white));
    }
}

// ---------------------------------------------------------------------------
// 6. PasswordStrengthBar
// ---------------------------------------------------------------------------
PasswordStrengthBar::PasswordStrengthBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(22);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            qOverload<>(&QWidget::update));
}

void PasswordStrengthBar::evaluate(const QString& password) {
    if (password.isEmpty()) {
        level_ = 0;
        label_.clear();
        update();
        return;
    }
    int score = 0;
    if (password.size() >= 6) ++score;
    if (password.size() >= 10) ++score;
    bool hasDigit = false, hasLetter = false, hasOther = false;
    for (const QChar ch : password) {
        if (ch.isDigit()) hasDigit = true;
        else if (ch.isLetter()) hasLetter = true;
        else hasOther = true;
    }
    if ((hasDigit && hasLetter) || hasOther) ++score;
    if (hasDigit && hasLetter && hasOther) ++score;

    if (score <= 1) {
        level_ = 1;
        label_ = QStringLiteral("安全强度：较弱");
    } else if (score == 2) {
        level_ = 2;
        label_ = QStringLiteral("安全强度：中等");
    } else {
        level_ = 3;
        label_ = QStringLiteral("安全强度：较强");
    }
    update();
}

void PasswordStrengthBar::paintEvent(QPaintEvent*) {
    if (level_ == 0) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = ThemeManager::instance().isDark();
    const QColor activeColor = (level_ == 1) ? QColor("#EF4444")
                                             : (level_ == 2 ? QColor("#F59E0B") : QColor("#10B981"));
    const QColor trackColor = dark ? QColor("#1E293B") : QColor("#E2E8F0");

    const qreal barW = 46.0;
    const qreal gap = 6.0;
    const qreal y = (height() - 6.0) * 0.5;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i) {
        p.setBrush(i < level_ ? activeColor : trackColor);
        p.drawRoundedRect(QRectF(i * (barW + gap), y, barW, 6.0), 3.0, 3.0);
    }

    QFont f = font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    p.setPen(activeColor);
    p.drawText(QRectF(3 * (barW + gap) + 6, 0, width() - 165, height()),
               Qt::AlignVCenter | Qt::AlignLeft, label_);
}

}  // namespace travel::ui
