// src/ui/spot_preview_card.h
// 景点搜索词条悬浮预览卡片（3 秒悬浮触发 · 移开自动淡出 · 云端代理取图 · 纯内存 LRU 缓存）
//
// 设计要点：
//   1. 全程异步 QNetworkAccessManager 请求服务端 `/api/spots/image`，绝不阻塞主线程；
//   2. 已加载图片仅保存在 QCache 内存缓存中，客户端零磁盘占用；
//   3. 加载中展示平滑对角流光（Shimmer）占位动画；加载失败优雅回退为自绘默认风景占位图；
//   4. 对鼠标完全透明（WA_TransparentForMouseEvents），且自动根据主窗口边界翻转/钳位，
//      绝不超出窗口边界，绝不干扰点击、滚动与键盘输入。
#pragma once

#include <QCache>
#include <QColor>
#include <QEasingCurve>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantAnimation>
#include <QWidget>

#include "app_theme.h"
#include "motion.h"
#include "theme.h"

namespace travel::ui {

struct SpotPreviewData {
    int uid = -1;
    QString name;
    QString category;
    QString region;
    QString ticket;
    double rating = 0.0;
    double heat = 0.0;
};

class SpotPreviewCard : public QWidget {
public:
    explicit SpotPreviewCard(QWidget* topHost)
        : QWidget(topHost),
          nam_(new QNetworkAccessManager(this)),
          cache_(64) {
        setObjectName(QStringLiteral("SpotHoverPreviewCard"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        resize(kOuterW, kOuterH);
        hide();

        // 占位流光（Shimmer）循环动画：仅在 Loading 状态运行，极低 CPU 开销
        shimmerAnim_ = new QVariantAnimation(this);
        shimmerAnim_->setDuration(1150);
        shimmerAnim_->setStartValue(0.0);
        shimmerAnim_->setEndValue(1.0);
        shimmerAnim_->setLoopCount(-1);
        QObject::connect(shimmerAnim_, &QVariantAnimation::valueChanged, this,
                         [this](const QVariant& v) {
                             shimmerPhase_ = v.toReal();
                             update();
                         });

        // 卡片淡入淡出动画
        cardAnim_ = new QVariantAnimation(this);
        QObject::connect(cardAnim_, &QVariantAnimation::valueChanged, this,
                         [this](const QVariant& v) {
                             opacity_ = v.toReal();
                             offsetY_ = hiding_ ? (6.0 * (1.0 - opacity_))
                                                : (10.0 * (1.0 - opacity_));
                             update();
                         });
        QObject::connect(cardAnim_, &QVariantAnimation::finished, this, [this]() {
            if (hiding_) {
                stopShimmer();
                hide();
                opacity_ = 0.0;
                hiding_ = false;
            } else {
                opacity_ = 1.0;
                offsetY_ = 0.0;
                update();
            }
        });

        // 图片加载完成后的轻柔显影动画
        imgFadeAnim_ = new QVariantAnimation(this);
        imgFadeAnim_->setDuration(200);
        imgFadeAnim_->setEasingCurve(motion::easeOut());
        imgFadeAnim_->setStartValue(0.0);
        imgFadeAnim_->setEndValue(1.0);
        QObject::connect(imgFadeAnim_, &QVariantAnimation::valueChanged, this,
                         [this](const QVariant& v) {
                             imgOpacity_ = v.toReal();
                             update();
                         });
    }

    ~SpotPreviewCard() override { abortActiveReply(); }

    void setServerBaseUrl(const QString& baseUrl) {
        serverBaseUrl_ = baseUrl.trimmed();
        while (serverBaseUrl_.endsWith(QLatin1Char('/'))) serverBaseUrl_.chop(1);
    }

    bool isShowingSpot(const QString& cacheKey) const {
        return isVisible() && !hiding_ && currentKey_ == cacheKey;
    }

    // 展示指定景点的悬浮预览卡（自动计算窗口内安全坐标 + 启动淡入 + 查内存缓存或异步拉取）
    void showForSpot(const SpotPreviewData& data, const QPoint& cursorGlobalPos,
                     const QRect& rowRectGlobal) {
        QWidget* host = parentWidget();
        if (host == nullptr) return;

        data_ = data;
        const QString key = cacheKeyFor(data.name, data.region);
        currentKey_ = key;
        ++requestToken_;

        positionSafely(host, cursorGlobalPos, rowRectGlobal);

        // 1) 优先命中纯内存缓存（二次悬浮 0ms 瞬时展示）
        if (QPixmap* hit = cache_.object(key)) {
            abortActiveReply();
            stopShimmer();
            pixmap_ = *hit;
            state_ = State::Loaded;
            imgOpacity_ = 1.0;
        } else {
            // 2) 未命中：先切入流光占位态，再异步请求云端接口
            pixmap_ = QPixmap();
            state_ = State::Loading;
            imgOpacity_ = 0.0;
            startShimmer();
            fetchFromServer(data, key, requestToken_);
        }

        // 启动平滑淡入
        hiding_ = false;
        show();
        raise();
        cardAnim_->stop();
        if (!motion::enabled()) {
            opacity_ = 1.0;
            offsetY_ = 0.0;
            update();
            return;
        }
        cardAnim_->setDuration(220);
        cardAnim_->setEasingCurve(motion::easeOut());
        cardAnim_->setStartValue(opacity_);
        cardAnim_->setEndValue(1.0);
        cardAnim_->start();
    }

    // 移开鼠标时平滑淡出，并中止未完成的网络请求
    void hideSmooth() {
        abortActiveReply();
        ++requestToken_;
        if (!isVisible() || hiding_) return;

        if (!motion::enabled()) {
            stopShimmer();
            opacity_ = 0.0;
            hide();
            return;
        }
        hiding_ = true;
        cardAnim_->stop();
        cardAnim_->setDuration(180);
        cardAnim_->setEasingCurve(motion::easeInOut());
        cardAnim_->setStartValue(opacity_);
        cardAnim_->setEndValue(0.0);
        cardAnim_->start();
    }

    static QString cacheKeyFor(const QString& name, const QString& region) {
        return name.trimmed() + QLatin1Char('|') + region.trimmed();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setOpacity(qBound<qreal>(0.0, opacity_, 1.0));

        const bool dark = ThemeManager::instance().isDark();
        const QRectF card = QRectF(rect()).adjusted(
            kPad, kPad + offsetY_, -kPad, -kPad + offsetY_);
        const qreal radius = 16.0;

        // 1. 柔和双层阴影
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(15, 23, 42, dark ? 56 : 20));
        p.drawRoundedRect(card.translated(0.0, 6.0).adjusted(-2.0, -1.0, 2.0, 3.0),
                          radius + 2.0, radius + 2.0);
        p.setBrush(QColor(15, 23, 42, dark ? 72 : 34));
        p.drawRoundedRect(card.translated(0.0, 3.0), radius, radius);

        // 2. 卡片底板与发丝描边（与 app_theme.h token 严格一致）
        const QColor surfaceCol = dark ? QColor(24, 34, 52)
                                       : QColor(QString::fromUtf8(bg::kSurface));
        const QColor borderCol = dark ? QColor(51, 65, 85)
                                      : QColor(QString::fromUtf8(line::kHair));
        p.setBrush(surfaceCol);
        p.setPen(QPen(borderCol, 1.0));
        p.drawRoundedRect(card, radius, radius);

        // 3. 顶部实景图区域（圆角 12px）
        const QRectF imgRect(card.left() + 10.0, card.top() + 10.0,
                             card.width() - 20.0, 162.0);
        QPainterPath imgClip;
        imgClip.addRoundedRect(imgRect, 12.0, 12.0);

        p.save();
        p.setClipPath(imgClip);
        if (state_ == State::Loading) {
            paintShimmer(p, imgRect, dark);
        } else if (state_ == State::Loaded && !pixmap_.isNull()) {
            paintFallbackScene(p, imgRect, false);  // 底层淡色铺底，图片显影更柔和
            p.save();
            p.setOpacity(p.opacity() * qBound<qreal>(0.0, imgOpacity_, 1.0));
            drawCoverPixmap(p, imgRect, pixmap_);
            p.restore();
            paintImageOverlayBadges(p, imgRect);
        } else {
            paintFallbackScene(p, imgRect, true);
            paintImageOverlayBadges(p, imgRect);
        }
        p.restore();

        // 图片区细边框
        p.setPen(QPen(QColor(dark ? 255 : 15, dark ? 255 : 23, dark ? 255 : 42, dark ? 20 : 16), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(imgRect, 12.0, 12.0);

        // 4. 底部景点标题与元信息
        const QColor titleCol = dark ? QColor(241, 245, 249)
                                     : QColor(QString::fromUtf8(ink::kTitle));
        const QColor mutedCol = dark ? QColor(148, 163, 184)
                                     : QColor(QString::fromUtf8(ink::kMuted));

        QFont titleFont = font();
        titleFont.setPixelSize(14);
        titleFont.setWeight(QFont::Bold);
        p.setFont(titleFont);
        p.setPen(titleCol);
        const QRectF titleRect(card.left() + 12.0, imgRect.bottom() + 9.0,
                               card.width() - 24.0, 22.0);
        const QString elidedTitle = QFontMetrics(titleFont).elidedText(
            data_.name, Qt::ElideRight, static_cast<int>(titleRect.width()));
        p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, elidedTitle);

        QFont metaFont = font();
        metaFont.setPixelSize(11);
        metaFont.setWeight(QFont::Medium);
        p.setFont(metaFont);
        p.setPen(mutedCol);

        QStringList parts;
        if (!data_.region.isEmpty()) parts << (QStringLiteral("📍 ") + data_.region);
        if (data_.heat > 0.5) {
            parts << QStringLiteral("🔥 %1").arg(data_.heat, 0, 'f', 0);
        }
        if (!data_.ticket.isEmpty()) {
            parts << (QStringLiteral("🎫 ") + data_.ticket);
        }
        const QString metaLine = parts.isEmpty()
                                     ? QStringLiteral("点击查看景点详情或一键地图导航")
                                     : parts.join(QStringLiteral("  ·  "));
        const QRectF metaRect(card.left() + 12.0, titleRect.bottom() + 2.0,
                              card.width() - 24.0, 20.0);
        const QString elidedMeta = QFontMetrics(metaFont).elidedText(
            metaLine, Qt::ElideRight, static_cast<int>(metaRect.width()));
        p.drawText(metaRect, Qt::AlignVCenter | Qt::AlignLeft, elidedMeta);
    }

private:
    enum class State { Loading, Loaded, Fallback };

    static constexpr int kPad = 12;
    static constexpr int kOuterW = 312;
    static constexpr int kOuterH = 264;

    void positionSafely(QWidget* host, const QPoint& cursorGlobalPos,
                        const QRect& rowRectGlobal) {
        const QPoint cursorLocal = host->mapFromGlobal(cursorGlobalPos);
        const QPoint rowCenterLocal = host->mapFromGlobal(rowRectGlobal.center());
        const int hostW = host->width();
        const int hostH = host->height();
        constexpr int kMargin = 10;
        constexpr int kGapX = 18;

        // 优先放在鼠标右侧；若右侧超出窗口边界则自动翻到鼠标左侧
        int x = cursorLocal.x() + kGapX;
        if (x + width() > hostW - kMargin) {
            x = cursorLocal.x() - width() - kGapX;
        }
        x = qBound(kMargin, x, qMax(kMargin, hostW - width() - kMargin));

        int y = rowCenterLocal.y() - height() / 2;
        y = qBound(kMargin, y, qMax(kMargin, hostH - height() - kMargin));
        move(x, y);
    }

    void startShimmer() {
        if (motion::enabled() && shimmerAnim_->state() != QAbstractAnimation::Running) {
            shimmerAnim_->start();
        }
    }

    void stopShimmer() {
        if (shimmerAnim_->state() == QAbstractAnimation::Running) {
            shimmerAnim_->stop();
        }
    }

    void abortActiveReply() {
        if (activeReply_) {
            QNetworkReply* r = activeReply_;
            activeReply_ = nullptr;
            r->abort();
            r->deleteLater();
        }
    }

    void fetchFromServer(const SpotPreviewData& data, const QString& key, quint64 token) {
        abortActiveReply();
        if (serverBaseUrl_.isEmpty() || data.name.trimmed().isEmpty()) {
            stopShimmer();
            state_ = State::Fallback;
            update();
            return;
        }

        QUrl url(serverBaseUrl_ + QStringLiteral("/api/spots/image"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("name"), data.name.trimmed());
        if (!data.region.trimmed().isEmpty()) {
            q.addQueryItem(QStringLiteral("region"), data.region.trimmed());
        }
        if (data.uid >= 0) {
            q.addQueryItem(QStringLiteral("uid"), QString::number(data.uid));
        }
        url.setQuery(q);

        QNetworkRequest req(url);
        req.setTransferTimeout(8000);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("TravelSystemDesktop/2.0"));

        QNetworkReply* reply = nam_->get(req);
        activeReply_ = reply;
        QObject::connect(reply, &QNetworkReply::finished, this, [this, reply, key, token]() {
            if (activeReply_ == reply) activeReply_ = nullptr;
            const bool stale = (token != requestToken_);
            const QByteArray bytes = reply->readAll();
            const int status =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool netOk = (reply->error() == QNetworkReply::NoError && status == 200);
            reply->deleteLater();

            QPixmap loaded;
            if (netOk && !bytes.isEmpty() && loaded.loadFromData(bytes) && !loaded.isNull()) {
                // 统一缩放到适合预览卡的清晰尺寸后再入内存缓存，控制 RAM 占用
                if (loaded.width() > 640 || loaded.height() > 480) {
                    loaded = loaded.scaled(640, 480, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
                cache_.insert(key, new QPixmap(loaded), 1);
                if (!stale && currentKey_ == key) {
                    stopShimmer();
                    pixmap_ = loaded;
                    state_ = State::Loaded;
                    if (motion::enabled()) {
                        imgFadeAnim_->stop();
                        imgFadeAnim_->start();
                    } else {
                        imgOpacity_ = 1.0;
                        update();
                    }
                }
            } else if (!stale && currentKey_ == key) {
                // 加载失败或云端无图：静默切换至美观的默认风景占位图，绝不弹错
                stopShimmer();
                state_ = State::Fallback;
                update();
            }
        });
    }

    void paintShimmer(QPainter& p, const QRectF& r, bool dark) const {
        const QColor base = dark ? QColor(30, 41, 59) : QColor(231, 238, 248);
        const QColor shine = dark ? QColor(51, 65, 85) : QColor(248, 251, 255);
        p.fillRect(r, base);

        // 平滑流光带
        const qreal span = r.width() * 1.6;
        const qreal cx = r.left() - r.width() * 0.3 + span * shimmerPhase_;
        QLinearGradient grad(cx - 75.0, r.top(), cx + 75.0, r.bottom());
        grad.setColorAt(0.0, base);
        grad.setColorAt(0.5, shine);
        grad.setColorAt(1.0, base);
        p.fillRect(r, grad);

        // 柔和的居中加载胶囊
        const QRectF pill(r.center().x() - 68.0, r.center().y() - 14.0, 136.0, 28.0);
        p.setPen(Qt::NoPen);
        p.setBrush(dark ? QColor(15, 23, 42, 165) : QColor(255, 255, 255, 210));
        p.drawRoundedRect(pill, 14.0, 14.0);

        QFont f = font();
        f.setPixelSize(11);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(dark ? QColor(203, 213, 225) : QColor(71, 85, 105));
        p.drawText(pill, Qt::AlignCenter, QStringLiteral("正在加载实景图…"));
    }

    void paintFallbackScene(QPainter& p, const QRectF& r, bool showHint) const {
        // 深海 → 极光风格默认矢量风景占位图
        QLinearGradient sky(r.topLeft(), r.bottomRight());
        sky.setColorAt(0.0, QColor(11, 30, 62));
        sky.setColorAt(0.55, QColor(30, 84, 196));
        sky.setColorAt(1.0, QColor(14, 116, 158));
        p.fillRect(r, sky);

        // 柔和晨日光晕
        QRadialGradient sun(QPointF(r.right() - 56.0, r.top() + 42.0), 46.0);
        sun.setColorAt(0.0, QColor(254, 240, 138, 170));
        sun.setColorAt(0.45, QColor(125, 211, 252, 70));
        sun.setColorAt(1.0, QColor(125, 211, 252, 0));
        p.fillRect(r, sun);

        // 远山与近山剪影
        QPainterPath farHill;
        farHill.moveTo(r.left(), r.bottom());
        farHill.lineTo(r.left(), r.bottom() - 52.0);
        farHill.quadTo(r.left() + r.width() * 0.28, r.bottom() - 96.0,
                       r.left() + r.width() * 0.56, r.bottom() - 58.0);
        farHill.quadTo(r.left() + r.width() * 0.80, r.bottom() - 88.0,
                       r.right(), r.bottom() - 48.0);
        farHill.lineTo(r.right(), r.bottom());
        farHill.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(7, 20, 39, 92));
        p.drawPath(farHill);

        QPainterPath nearHill;
        nearHill.moveTo(r.left(), r.bottom());
        nearHill.lineTo(r.left(), r.bottom() - 32.0);
        nearHill.quadTo(r.left() + r.width() * 0.35, r.bottom() - 62.0,
                        r.left() + r.width() * 0.68, r.bottom() - 28.0);
        nearHill.quadTo(r.left() + r.width() * 0.86, r.bottom() - 44.0,
                        r.right(), r.bottom() - 24.0);
        nearHill.lineTo(r.right(), r.bottom());
        nearHill.closeSubpath();
        p.setBrush(QColor(7, 20, 39, 145));
        p.drawPath(nearHill);

        if (showHint) {
            const QRectF pill(r.center().x() - 54.0, r.center().y() - 15.0, 108.0, 26.0);
            p.setBrush(QColor(7, 20, 39, 140));
            p.setPen(QPen(QColor(255, 255, 255, 55), 1.0));
            p.drawRoundedRect(pill, 13.0, 13.0);
            QFont f = font();
            f.setPixelSize(11);
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
            p.setPen(QColor(224, 242, 254));
            p.drawText(pill, Qt::AlignCenter, QStringLiteral("暂无实景预览"));
        }
    }

    void drawCoverPixmap(QPainter& p, const QRectF& target, const QPixmap& pm) const {
        const QSizeF src = pm.size();
        if (src.isEmpty()) return;
        const qreal scale = qMax(target.width() / src.width(), target.height() / src.height());
        const qreal drawW = src.width() * scale;
        const qreal drawH = src.height() * scale;
        const QRectF dst(target.center().x() - drawW / 2.0,
                         target.center().y() - drawH / 2.0, drawW, drawH);
        p.drawPixmap(dst, pm, QRectF(QPointF(0, 0), src));
    }

    void paintImageOverlayBadges(QPainter& p, const QRectF& r) const {
        // 底部轻柔暗角，保证文字徽章在任意亮图上清晰可读
        QLinearGradient scrim(r.left(), r.bottom() - 52.0, r.left(), r.bottom());
        scrim.setColorAt(0.0, QColor(7, 20, 39, 0));
        scrim.setColorAt(1.0, QColor(7, 20, 39, 178));
        p.fillRect(QRectF(r.left(), r.bottom() - 52.0, r.width(), 52.0), scrim);

        QFont f = font();
        f.setPixelSize(11);
        f.setWeight(QFont::Bold);
        p.setFont(f);
        const QFontMetrics fm(f);

        // 左下：类别胶囊
        if (!data_.category.isEmpty()) {
            const QString cat = data_.category;
            const int cw = qMin(130, fm.horizontalAdvance(cat) + 18);
            const QRectF cRect(r.left() + 8.0, r.bottom() - 28.0, cw, 21.0);
            p.setPen(QPen(QColor(255, 255, 255, 55), 1.0));
            p.setBrush(QColor(15, 23, 42, 160));
            p.drawRoundedRect(cRect, 10.5, 10.5);
            p.setPen(QColor(224, 242, 254));
            p.drawText(cRect, Qt::AlignCenter, fm.elidedText(cat, Qt::ElideRight, cw - 10));
        }

        // 右下：金色评分胶囊
        if (data_.rating > 0.05) {
            const QString rat = QStringLiteral("★ %1").arg(data_.rating, 0, 'f', 2);
            const int rw = fm.horizontalAdvance(rat) + 16;
            const QRectF rRect(r.right() - rw - 8.0, r.bottom() - 28.0, rw, 21.0);
            p.setPen(QPen(QColor(253, 224, 71, 95), 1.0));
            p.setBrush(QColor(15, 23, 42, 175));
            p.drawRoundedRect(rRect, 10.5, 10.5);
            p.setPen(QColor(253, 224, 71));
            p.drawText(rRect, Qt::AlignCenter, rat);
        }
    }

    QNetworkAccessManager* nam_ = nullptr;
    QPointer<QNetworkReply> activeReply_;
    QCache<QString, QPixmap> cache_;
    QVariantAnimation* shimmerAnim_ = nullptr;
    QVariantAnimation* cardAnim_ = nullptr;
    QVariantAnimation* imgFadeAnim_ = nullptr;

    QString serverBaseUrl_;
    QString currentKey_;
    SpotPreviewData data_;
    QPixmap pixmap_;
    State state_ = State::Loading;
    quint64 requestToken_ = 0;

    bool hiding_ = false;
    qreal opacity_ = 0.0;
    qreal offsetY_ = 10.0;
    qreal shimmerPhase_ = 0.0;
    qreal imgOpacity_ = 1.0;
};

}  // namespace travel::ui
