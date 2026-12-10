// src/ui/app_icons.h
// 自绘高分矢量应用图标与导航图标（跨平台无乱码、支持 HiDPI、零外部资源依赖）
#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QString>
#include <cmath>

namespace travel::ui {

inline QPixmap makeBrandLogoPixmap(int size = 44) {
    const int S = size * 2;  // 2x 超采样抗锯齿
    QPixmap pm(S, S);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 渐变圆角底板
    QLinearGradient bg(0, 0, S, S);
    bg.setColorAt(0.0, QColor(37, 99, 235));
    bg.setColorAt(0.55, QColor(14, 165, 233));
    bg.setColorAt(1.0, QColor(6, 182, 212));
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(S * 0.04, S * 0.04, S * 0.92, S * 0.92), S * 0.24, S * 0.24);

    // 白色水滴定位针
    const double cx = S * 0.5;
    const double cy = S * 0.43;
    const double r = S * 0.24;
    QPainterPath pin;
    pin.moveTo(cx, S * 0.82);
    pin.cubicTo(cx - r * 1.15, cy + r * 0.68, cx - r * 1.08, cy - r * 0.35, cx, cy - r);
    pin.cubicTo(cx + r * 1.08, cy - r * 0.35, cx + r * 1.15, cy + r * 0.68, cx, S * 0.82);
    pin.closeSubpath();
    p.setBrush(QColor(255, 255, 255, 248));
    p.drawPath(pin);

    // 中心深蓝罗盘圆与金色星芒
    const double ir = r * 0.54;
    p.setBrush(QColor(29, 78, 216));
    p.drawEllipse(QPointF(cx, cy), ir, ir);

    const double sr = ir * 0.72;
    const double si = ir * 0.28;
    QPolygonF star;
    star << QPointF(cx, cy - sr) << QPointF(cx + si, cy - si)
         << QPointF(cx + sr, cy) << QPointF(cx + si, cy + si)
         << QPointF(cx, cy + sr) << QPointF(cx - si, cy + si)
         << QPointF(cx - sr, cy) << QPointF(cx - si, cy - si);
    p.setBrush(QColor(253, 224, 71));
    p.drawPolygon(star);
    p.end();

    pm.setDevicePixelRatio(2.0);
    return pm;
}

inline QIcon makeAppWindowIcon() {
    QIcon icon;
    icon.addPixmap(makeBrandLogoPixmap(16));
    icon.addPixmap(makeBrandLogoPixmap(32));
    icon.addPixmap(makeBrandLogoPixmap(64));
    return icon;
}

enum class NavIconKind { Home, Discover, RouteMap, DiaryAi, AiChat, User, Community, AdminShield };

// 圆形渐变头像：首字母 + 按 uid 轮换的配色（不依赖任何外部图片）
inline QPixmap makeUserAvatarPixmap(const QString& name, int size, int uid) {
    static const QColor kPairs[5][2] = {
        {QColor("#2563eb"), QColor("#38bdf8")}, {QColor("#7c3aed"), QColor("#c084fc")},
        {QColor("#059669"), QColor("#34d399")}, {QColor("#d97706"), QColor("#fbbf24")},
        {QColor("#dc2626"), QColor("#fb7185")},
    };
    const int idx = uid > 0 ? (uid % 5) : 0;
    const int S = size * 2;  // 2x 超采样
    QPixmap pm(S, S);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient gradient(0, 0, S, S);
    gradient.setColorAt(0.0, uid > 0 ? kPairs[idx][0] : QColor("#64748b"));
    gradient.setColorAt(1.0, uid > 0 ? kPairs[idx][1] : QColor("#94a3b8"));
    p.setPen(Qt::NoPen);
    p.setBrush(gradient);
    p.drawEllipse(QRectF(1, 1, S - 2, S - 2));

    const QString trimmed = name.trimmed();
    const QString initial = trimmed.isEmpty() ? QStringLiteral("?") : trimmed.left(1).toUpper();
    QFont font = p.font();
    font.setPixelSize(qRound(S * 0.44));
    font.setBold(true);
    p.setFont(font);
    p.setPen(Qt::white);
    p.drawText(QRectF(0, 0, S, S), Qt::AlignCenter, initial);
    p.end();
    pm.setDevicePixelRatio(2.0);
    return pm;
}

// 头像统一入口：磁盘上有自定义头像就按「居中正方形裁切 + 圆形蒙版」画出来，
// 没有就退回首字母头像。所有出现头像的地方都走这里，保证一处换头像全局一致。
inline QPixmap makeAvatarPixmap(const QString& avatarFile, const QString& name, int size, int uid) {
    if (!avatarFile.isEmpty()) {
        QImage image(avatarFile);
        if (!image.isNull()) {
            const int S = size * 2;
            // 先按「短边铺满」缩放，再从中心裁成正方形，最后用圆形蒙版裁切
            const QImage scaled =
                image.scaled(S, S, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            QPixmap pm(S, S);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            QPainterPath clip;
            clip.addEllipse(QRectF(1, 1, S - 2, S - 2));
            p.setClipPath(clip);
            p.drawImage(QPointF((S - scaled.width()) / 2.0, (S - scaled.height()) / 2.0), scaled);
            p.setClipping(false);
            // 一圈半透明白描边，深色渐变底上也能和背景分开
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(255, 255, 255, 190), qMax(1.0, S * 0.035)));
            p.drawEllipse(QRectF(1, 1, S - 2, S - 2));
            p.end();
            pm.setDevicePixelRatio(2.0);
            return pm;
        }
    }
    return makeUserAvatarPixmap(name, size, uid);
}

inline QIcon makeNavIcon(NavIconKind kind, const QColor& stroke = QColor(226, 232, 240)) {
    const int S = 40;
    QPixmap pm(S, S);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(stroke, 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    if (kind == NavIconKind::Home) {
        // 精致四宫格 / 首页屋檐
        QPainterPath roof;
        roof.moveTo(8, 19);
        roof.lineTo(20, 8);
        roof.lineTo(32, 19);
        p.drawPath(roof);
        p.drawRoundedRect(QRectF(11, 18, 18, 14), 2.5, 2.5);
        p.drawLine(QPointF(20, 24), QPointF(20, 32));
    } else if (kind == NavIconKind::Discover) {
        // 指南针圆盘 + 菱形指针
        p.drawEllipse(QPointF(20, 20), 12.5, 12.5);
        QPolygonF needle;
        needle << QPointF(25, 15) << QPointF(22, 22) << QPointF(15, 25) << QPointF(18, 18);
        p.setBrush(stroke);
        p.setPen(Qt::NoPen);
        p.drawPolygon(needle);
    } else if (kind == NavIconKind::RouteMap) {
        // 定位针 + 折线轨迹
        QPainterPath pin;
        pin.moveTo(20, 33);
        pin.cubicTo(10, 24, 10, 14, 20, 9);
        pin.cubicTo(30, 14, 30, 24, 20, 33);
        p.drawPath(pin);
        p.setBrush(stroke);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(20, 18), 3.4, 3.4);
    } else if (kind == NavIconKind::AiChat) {
        // 现代 AI 对话气泡 + 双星芒
        QPainterPath bubble;
        bubble.addRoundedRect(QRectF(7, 8, 25, 19), 6, 6);
        p.drawPath(bubble);
        QPainterPath tail;
        tail.moveTo(13, 27);
        tail.lineTo(10, 33);
        tail.lineTo(19, 27);
        p.drawPath(tail);
        QPolygonF spark;
        const double sx = 20.0, sy = 17.5;
        spark << QPointF(sx, sy - 5.5) << QPointF(sx + 1.8, sy - 1.8)
              << QPointF(sx + 5.5, sy) << QPointF(sx + 1.8, sy + 1.8)
              << QPointF(sx, sy + 5.5) << QPointF(sx - 1.8, sy + 1.8)
              << QPointF(sx - 5.5, sy) << QPointF(sx - 1.8, sy - 1.8);
        p.setBrush(QColor(253, 224, 71));
        p.setPen(Qt::NoPen);
        p.drawPolygon(spark);
    } else if (kind == NavIconKind::User) {
        // 个人中心：头像 + 肩线
        p.drawEllipse(QPointF(20, 15.5), 5.6, 5.6);
        QPainterPath shoulders;
        shoulders.moveTo(9.5, 31.5);
        shoulders.cubicTo(10.5, 23.5, 15.0, 21.2, 20.0, 21.2);
        shoulders.cubicTo(25.0, 21.2, 29.5, 23.5, 30.5, 31.5);
        p.drawPath(shoulders);
    } else if (kind == NavIconKind::Community) {
        // 旅友广场：双人互联轮廓
        p.drawEllipse(QPointF(15.5, 14.5), 4.6, 4.6);
        QPainterPath s1;
        s1.moveTo(7.5, 30.0);
        s1.cubicTo(8.5, 23.0, 12.0, 21.0, 15.5, 21.0);
        s1.cubicTo(19.0, 21.0, 22.5, 23.0, 23.5, 30.0);
        p.drawPath(s1);
        p.drawEllipse(QPointF(26.2, 16.0), 3.6, 3.6);
        QPainterPath s2;
        s2.moveTo(23.5, 22.0);
        s2.cubicTo(26.8, 21.5, 30.5, 23.5, 32.2, 29.5);
        p.drawPath(s2);
    } else if (kind == NavIconKind::AdminShield) {
        // 管理员控制台：盾牌 + 金色对勾
        QPainterPath shield;
        shield.moveTo(20, 7.5);
        shield.lineTo(31, 11.5);
        shield.lineTo(31, 20.5);
        shield.cubicTo(31, 27.0, 25.8, 31.2, 20, 33.5);
        shield.cubicTo(14.2, 31.2, 9, 27.0, 9, 20.5);
        shield.lineTo(9, 11.5);
        shield.closeSubpath();
        p.drawPath(shield);
        QPen checkPen(QColor(253, 224, 71), 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(checkPen);
        p.drawLine(QPointF(15.2, 20.4), QPointF(18.6, 23.8));
        p.drawLine(QPointF(18.6, 23.8), QPointF(25.2, 16.6));
    } else {
        // 日记书页 + AI 星光
        p.drawRoundedRect(QRectF(9, 8, 22, 24), 3.5, 3.5);
        p.drawLine(QPointF(14, 15), QPointF(26, 15));
        p.drawLine(QPointF(14, 21), QPointF(22, 21));
        QPolygonF spark;
        const double sx = 27.5, sy = 26.5;
        spark << QPointF(sx, sy - 5.5) << QPointF(sx + 1.8, sy - 1.8)
              << QPointF(sx + 5.5, sy) << QPointF(sx + 1.8, sy + 1.8)
              << QPointF(sx, sy + 5.5) << QPointF(sx - 1.8, sy + 1.8)
              << QPointF(sx - 5.5, sy) << QPointF(sx - 1.8, sy - 1.8);
        p.setBrush(QColor(253, 224, 71));
        p.setPen(Qt::NoPen);
        p.drawPolygon(spark);
    }

    p.end();
    pm.setDevicePixelRatio(2.0);
    return QIcon(pm);
}

}  // namespace travel::ui
