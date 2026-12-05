// src/ui/splash_screen.cpp
// 开屏动画「AI 智算路网」的 Qt 实现。所有坐标都取自设计稿的 1100×660 画布，
// 绘制前统一按窗口实际宽度缩放，因此在任何屏幕尺寸下版式都不会变形。

#include "splash_screen.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QRadialGradient>
#include <QScreen>
#include <QSizeF>
#include <QTimer>
#include <QtMath>

#include <cmath>

#include "app_icons.h"

namespace travel::ui {
namespace {

// ---------------------------------------------------------------------------
// 时间轴（毫秒）。与 splash_preview.html 的 keyframes 逐条对应：
//   0.00–0.30 底色 / 星图淡入      0.26–0.92 扫描波点亮路网
//   0.62–1.30 AI 铺出备选路线      1.03–1.67 选定路线描出
//   1.69–2.21 光标沿线抵达         2.30–2.84 上移淡出 → 登录页
// ---------------------------------------------------------------------------
constexpr double kTotalMs = 2840.0;
constexpr double kFadeStartMs = 2300.0;

// 设计画布尺寸
constexpr double kW = 1100.0;
constexpr double kH = 660.0;

// 中央内容纵向锚点（由 132px logo + 22px 间距 + 标题 + 胶囊逐级推出）
constexpr double kLogoCenterY = 196.0;
constexpr double kLogoSize = 132.0;
constexpr double kBrandCenterY = 306.0;
constexpr double kSubtitleCenterY = 348.0;
constexpr double kChipsCenterY = 395.0;
constexpr double kProgressTop = 496.0;
constexpr double kProgressWidth = 360.0;
constexpr double kCornerBaseline = 636.0;

double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

// 某个阶段从 startMs 开始的进度（0–1）
double phaseAt(double t, double startMs, double durMs) {
    if (durMs <= 0.0) return t >= startMs ? 1.0 : 0.0;
    return clamp01((t - startMs) / durMs);
}

double easeOutCubic(double p) {
    const double q = 1.0 - p;
    return 1.0 - q * q * q;
}

// 冲过头再回落：logo 弹出、节点点亮都用它，比纯缓出更有"落位"感
double easeOutBack(double p) {
    constexpr double c1 = 1.70158;
    constexpr double c3 = c1 + 1.0;
    const double q = p - 1.0;
    return 1.0 + c3 * q * q * q + c1 * q * q;
}

double easeInOutCubic(double p) {
    return p < 0.5 ? 4.0 * p * p * p : 1.0 - std::pow(-2.0 * p + 2.0, 3.0) / 2.0;
}

double easeInOutQuad(double p) {
    return p < 0.5 ? 2.0 * p * p : 1.0 - std::pow(-2.0 * p + 2.0, 2.0) / 2.0;
}

// 扫描波：自西向东，x 越小越先点亮。系数与设计稿一致（240–880ms 之间）
double waveDelay(double x) { return 240.0 + (x - 150.0) / 900.0 * 640.0; }

QColor rgba(const QColor& base, double alpha) {
    QColor c = base;
    c.setAlphaF(clamp01(alpha) * base.alphaF());
    return c;
}

// ---------------------------------------------------------------------------
// 路网数据：节点按真实经纬度的相对位置摆放（上北下南，西左东右）
// ---------------------------------------------------------------------------
struct NetNode {
    double x;
    double y;
};

struct NetEdge {
    double x1;
    double y1;
    double x2;
    double y2;
};

struct NetLabel {
    double x;
    double y;  // 基线
    const char* text;
};

const NetNode kNodes[] = {
    {171, 236},  // 乌鲁木齐
    {250, 452},  // 拉萨
    {370, 382},  // 兰州
    {330, 440},  // 成都
    {330, 540},  // 昆明
    {430, 330},  // 西安
    {620, 300},  // 郑州
    {688, 438},  // 武汉
    {800, 255},  // 北京
    {946, 372},  // 上海
    {872, 402},  // 杭州
    {700, 606},  // 广州
    {600, 180},  // 无名中继
    {720, 150},
    {990, 290},
};

const NetEdge kEdges[] = {
    {171, 236, 250, 452}, {250, 452, 330, 440}, {370, 382, 171, 236},
    {370, 382, 330, 440}, {370, 382, 430, 330}, {330, 440, 330, 540},
    {330, 440, 430, 330}, {430, 330, 620, 300}, {430, 330, 800, 255},
    {430, 330, 688, 438}, {620, 300, 800, 255}, {620, 300, 688, 438},
    {620, 300, 946, 372}, {688, 438, 946, 372}, {800, 255, 946, 372},
    {946, 372, 872, 402}, {872, 402, 700, 606}, {700, 606, 688, 438},
    {430, 330, 720, 150}, {720, 150, 800, 255}, {990, 290, 946, 372},
    {600, 180, 800, 255}, {600, 180, 720, 150}, {330, 540, 700, 606},
};

const NetLabel kLabels[] = {
    {183, 240, "乌鲁木齐"},
    {198, 444, "拉萨"},
    {324, 376, "兰州"},
    {342, 454, "成都"},
    {282, 548, "昆明"},
    {408, 318, "西安"},
    {628, 274, "郑州"},
    {700, 452, "武汉"},
    {812, 259, "北京"},
    {958, 376, "上海"},
    {884, 419, "杭州"},
    {712, 620, "广州"},
};

// AI 先铺出来、最终没被选中的两条备选路线
const QPointF kAltRouteA[] = {{700, 606}, {688, 438}, {946, 372}};
const QPointF kAltRouteB[] = {{800, 255}, {872, 402}, {700, 606}};

// 选定的主干线：昆明 → 成都 → 兰州 → 西安 → 郑州 → 武汉 → 杭州 → 北京
const QPointF kRoute[] = {{330, 540}, {330, 440}, {370, 382}, {430, 330},
                          {620, 300}, {688, 438}, {872, 402}, {800, 255}};

QPolygonF toPolygon(const QPointF* pts, int count) {
    QPolygonF poly;
    poly.reserve(count);
    for (int i = 0; i < count; ++i) poly << pts[i];
    return poly;
}

// 取折线的前 ratio 段：描边动画与光标位置都靠它，避免用 dash 近似导致的端点偏移
QPolygonF partialPolyline(const QPointF* pts, int count, double ratio) {
    if (count < 2 || ratio <= 0.0) return {};
    double total = 0.0;
    for (int i = 1; i < count; ++i) total += QLineF(pts[i - 1], pts[i]).length();
    const double target = total * clamp01(ratio);

    QPolygonF out;
    out.reserve(count + 1);
    out << pts[0];
    double walked = 0.0;
    for (int i = 1; i < count; ++i) {
        const double segLen = QLineF(pts[i - 1], pts[i]).length();
        if (walked + segLen >= target) {
            const double f = segLen > 0.0 ? (target - walked) / segLen : 0.0;
            out << pts[i - 1] + (pts[i] - pts[i - 1]) * f;
            return out;
        }
        walked += segLen;
        out << pts[i];
    }
    return out;
}

// 胶囊底板：圆角矩形 + 细边 + 极淡白底
void drawChip(QPainter& p, const QRectF& rect, const QString& text, double alpha,
              const QFont& font) {
    // 深色玻璃底而不是白色微透明底：主干线正好从第三个胶囊上穿过，
    // 白底 4.5% 完全压不住 2px 的青色亮线，标签会糊成一片。
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(9, 16, 31, qRound(122 * alpha)));
    p.drawRoundedRect(rect, rect.height() / 2.0, rect.height() / 2.0);
    p.setBrush(rgba(QColor(255, 255, 255), alpha * 0.05));
    p.drawRoundedRect(rect.adjusted(1.0, 1.0, -1.0, -1.0), rect.height() / 2.0,
                      rect.height() / 2.0);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(rgba(QColor(148, 163, 184), alpha * 0.26), 1.0));
    p.drawRoundedRect(rect, rect.height() / 2.0, rect.height() / 2.0);
    p.setFont(font);
    p.setPen(rgba(QColor(203, 213, 225), alpha));
    p.drawText(rect, Qt::AlignCenter, text);
}

}  // namespace

SplashScreen::SplashScreen(QWidget* parent) : QWidget(parent) {
    // 无边框 + 置顶 + 透明底：圆角由 paintEvent 自己裁剪，桌面不会露黑边
    setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);

    const QScreen* screen = QGuiApplication::primaryScreen();
    const QRect avail = screen != nullptr ? screen->availableGeometry() : QRect(0, 0, 1100, 660);
    const double fit = qMin(avail.width() * 0.94 / kW, avail.height() * 0.92 / kH);
    const double scale = qBound(0.55, fit, 1.0);
    const int w = qRound(kW * scale);
    const int h = qRound(kH * scale);
    setFixedSize(w, h);
    move(avail.center() - QPoint(w / 2, h / 2));

    // 星点：固定种子，保证每次开机看到的是同一片星空
    QRandomGenerator rng(0x7A0U);
    stars_.reserve(34);
    for (int i = 0; i < 34; ++i) {
        Star s;
        s.x = rng.bounded(1000) / 1000.0 * kW;
        s.y = rng.bounded(1000) / 1000.0 * kH * 0.82;
        s.r = 0.5 + rng.bounded(1000) / 1000.0 * 0.9;
        s.phase = rng.bounded(1000) / 1000.0 * 2.0 * M_PI;
        s.period = 2.0 + rng.bounded(1000) / 1000.0 * 2.2;
        stars_.append(s);
    }

    timer_ = new QTimer(this);
    timer_->setTimerType(Qt::PreciseTimer);
    timer_->setInterval(16);
    connect(timer_, &QTimer::timeout, this, &SplashScreen::tick);
}

void SplashScreen::run(const std::function<void()>& onRevealBeforeFade) {
    onReveal_ = onRevealBeforeFade;
    revealed_ = false;
    t_ = 0.0;
    update();
    // 先把深色底画出来：紧接着就要构造主窗口（同步阻塞几十毫秒），
    // 没有这一帧的话窗口会空一段时间，看起来像闪了一下白。
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    raise();
    activateWindow();
    setFocus();

    QEventLoop loop;
    connect(this, &SplashScreen::finished, &loop, &QEventLoop::quit);
    running_ = true;
    clock_.start();
    timer_->start();
    loop.exec();
    hide();
}

void SplashScreen::captureAt(int ms, const QString& path) {
    // TS_SPLASH_CAPTURE_MS 可覆盖截帧时刻，方便一次编出多帧对比（验收脚本也用得上）
    bool ok = false;
    const int envMs = qEnvironmentVariableIntValue("TS_SPLASH_CAPTURE_MS", &ok);
    captureMs_ = qBound(0, ok ? envMs : ms, static_cast<int>(kTotalMs));
    capturePath_ = path;
}

void SplashScreen::skip() {
    if (!running_) return;
    t_ = qMax(t_, kFadeStartMs + 1.0);
}

void SplashScreen::tick() {
    if (!running_) return;

    // 逐帧累加而不是用总耗时：主窗口构造那几十毫秒的阻塞不该被算进时间轴，
    // 否则开屏会"跳帧"直接跳到后半段。单帧上限 50ms 用于吸收系统卡顿。
    const double dt = static_cast<double>(clock_.restart());
    t_ += qBound(0.0, dt, 50.0);

    if (captureMs_ > 0 && t_ >= captureMs_) {
        const QPixmap shot = grab();
        captureMs_ = -1;
        if (shot.save(capturePath_)) {
            qInfo("splash screenshot saved: %s", qPrintable(capturePath_));
        } else {
            qWarning("failed to save splash screenshot: %s", qPrintable(capturePath_));
        }
        finishPlayback();
        return;
    }

    if (!revealed_ && t_ >= kFadeStartMs) {
        revealed_ = true;
        if (onReveal_) onReveal_();
    }

    update();
    if (t_ >= kTotalMs) finishPlayback();
}

void SplashScreen::finishPlayback() {
    if (!running_) return;
    running_ = false;
    if (timer_ != nullptr) timer_->stop();
    emit finished();
}

void SplashScreen::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Space ||
        event->key() == Qt::Key_Return) {
        skip();
        return;
    }
    QWidget::keyPressEvent(event);
}

void SplashScreen::mousePressEvent(QMouseEvent* event) {
    Q_UNUSED(event);
    skip();
}

void SplashScreen::buildBackground() {
    const double dpr = devicePixelRatioF();
    if (!background_.isNull() && qFuzzyCompare(backgroundDpr_, dpr)) return;
    backgroundDpr_ = dpr;

    const int pxW = qRound(kW * dpr);
    const int pxH = qRound(kH * dpr);
    background_ = QPixmap(pxW, pxH);
    background_.fill(Qt::transparent);
    background_.setDevicePixelRatio(dpr);

    QPainter p(&background_);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 底色：深蓝自上而下略微变亮，和登录页左栏同一条色带
    QLinearGradient base(0, 0, 0, kH);
    base.setColorAt(0.0, QColor(11, 19, 36));
    base.setColorAt(0.52, QColor(16, 28, 51));
    base.setColorAt(1.0, QColor(22, 34, 61));
    p.fillRect(QRectF(0, 0, kW, kH), base);

    // 三处光晕：中央偏上是主光源，右上偏青、左下偏蓝
    const struct {
        QPointF center;
        double radius;
        QColor color;
    } glows[] = {
        {{550, 290}, 720, QColor(37, 99, 235, 77)},
        {{924, 79}, 620, QColor(6, 182, 212, 41)},
        {{132, 607}, 560, QColor(29, 78, 216, 46)},
    };
    for (const auto& g : glows) {
        QRadialGradient grad(g.center, g.radius);
        grad.setColorAt(0.0, g.color);
        grad.setColorAt(1.0, QColor(g.color.red(), g.color.green(), g.color.blue(), 0));
        p.setPen(Qt::NoPen);
        p.setBrush(grad);
        p.drawEllipse(g.center, g.radius, g.radius);
    }

    // 细网格：只在中央椭圆内出现，边缘自然消失
    p.save();
    QPainterPath gridClip;
    gridClip.addEllipse(QPointF(550, 300), 600, 420);
    p.setClipPath(gridClip);
    p.setPen(QPen(QColor(148, 163, 184, 23), 1.0));
    for (double x = 0; x <= kW; x += 46.0) p.drawLine(QPointF(x, 0), QPointF(x, kH));
    for (double y = 0; y <= kH; y += 46.0) p.drawLine(QPointF(0, y), QPointF(kW, y));
    p.restore();
}

void SplashScreen::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    buildBackground();

    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing |
                     QPainter::SmoothPixmapTransform);

    const double sx = width() / kW;

    // 圆角裁剪：透明窗口里只保留 14px 圆角卡片，四角直接透出桌面
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, width(), height()), 14.0 * sx, 14.0 * sx);
    p.setClipPath(clip);

    // 退场：整体上移 16px、放大 1.8%，同时淡到透明（对应 keyframes splashOut）
    const double out = easeInOutCubic(phaseAt(t_, kFadeStartMs, kTotalMs - kFadeStartMs));
    p.setOpacity(1.0 - out);

    p.save();
    p.translate(kW * sx / 2.0, kH * sx / 2.0);
    p.scale(1.0 + 0.018 * out, 1.0 + 0.018 * out);
    p.translate(-kW * sx / 2.0, -kH * sx / 2.0 - 16.0 * sx * out);
    p.scale(sx, sx);

    paintScene(p, t_);
    p.restore();

    p.end();
}

void SplashScreen::paintScene(QPainter& p, double t) {
    const QColor kNodeColor(34, 211, 238);
    const QColor kSkyColor(56, 189, 248);
    const QColor kDimColor(148, 163, 184);

    // ---- 1. 背景：呼吸式缓慢放大（1.2% 幅度，肉眼只感到"在呼吸"） ----
    const double breath = 1.0 + 0.012 * std::sin(t / 3200.0 * 2.0 * M_PI);
    const double bw = kW * breath;
    const double bh = kH * breath;
    p.drawPixmap(QRectF((kW - bw) / 2.0, (kH - bh) / 2.0, bw, bh), background_,
                 QRectF(0, 0, background_.width(), background_.height()));

    // ---- 2. 星点：150ms 起淡入，各自以不同周期闪烁 ----
    const double starAppear = phaseAt(t, 150, 900);
    p.setPen(Qt::NoPen);
    for (const Star& s : stars_) {
        const double twinkle = 0.12 + 0.48 * (0.5 + 0.5 * std::sin(s.phase + t / 1000.0 * 2.0 * M_PI / s.period));
        p.setBrush(rgba(QColor(224, 242, 254), twinkle * starAppear));
        p.drawEllipse(QPointF(s.x, s.y), s.r, s.r);
    }

    // ---- 3. 文字区暗角：把路网压到文字后面，避免细线与标题抢注意力 ----
    {
        const double a = phaseAt(t, 220, 900);
        p.save();
        // 圆形径向渐变压扁成 700×460 的椭圆
        p.translate(550, 297);
        p.scale(1.0, 230.0 / 350.0);
        p.translate(-550, -297);
        QRadialGradient scrim(QPointF(550, 297), 350);
        scrim.setColorAt(0.0, QColor(9, 16, 31, qRound(219 * a)));
        scrim.setColorAt(0.48, QColor(9, 16, 31, qRound(140 * a)));
        scrim.setColorAt(1.0, QColor(9, 16, 31, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(scrim);
        p.drawEllipse(QPointF(550, 297), 350, 350);
        p.restore();
    }

    // ---- 4. 路网：细边由扫描波依次点亮 ----
    for (const NetEdge& e : kEdges) {
        const double a = phaseAt(t, waveDelay(qMin(e.x1, e.x2)), 460);
        if (a <= 0.0) continue;
        p.setPen(QPen(rgba(kDimColor, 0.20 * a), 1.0));
        p.drawLine(QPointF(e.x1, e.y1), QPointF(e.x2, e.y2));
    }

    // ---- 5. 备选路线：AI 铺出的两条虚线方案 ----
    const struct {
        const QPointF* pts;
        int count;
        double startMs;
    } alts[] = {
        {kAltRouteA, 3, 620},
        {kAltRouteB, 3, 700},
    };
    for (const auto& alt : alts) {
        const double a = phaseAt(t, alt.startMs, 560) * 0.75;
        if (a <= 0.0) continue;
        QPen pen(rgba(kDimColor, 0.50 * a), 1.1);
        pen.setDashPattern({5.0, 8.0});
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(toPolygon(alt.pts, alt.count));
    }

    // ---- 6. 节点：先弹光晕再落圆点 ----
    for (const NetNode& n : kNodes) {
        const double base = waveDelay(n.x);
        const double dot = phaseAt(t, base, 520);
        if (dot <= 0.0) continue;
        const double dotScale = 0.25 + 0.75 * easeOutBack(dot);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(rgba(kNodeColor, 0.45 * dot), 1.0));
        p.drawEllipse(QPointF(n.x, n.y), 6.0 * dotScale, 6.0 * dotScale);

        p.setPen(Qt::NoPen);
        p.setBrush(rgba(kNodeColor, dot));
        p.drawEllipse(QPointF(n.x, n.y), 2.4 * dotScale, 2.4 * dotScale);
    }

    // ---- 7. 地名：让抽象路网落到真实地理上 ----
    {
        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(10);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
        p.setFont(f);
        for (const NetLabel& l : kLabels) {
            const double a = phaseAt(t, waveDelay(l.x) - 40, 520);
            if (a <= 0.0) continue;
            p.setPen(rgba(kDimColor, 0.70 * a));
            p.drawText(QPointF(l.x, l.y), QString::fromUtf8(l.text));
        }
    }

    // ---- 8. 主干线：渐变描边 + 三层外发光 ----
    {
        const double draw = easeInOutQuad(phaseAt(t, 1030, 640));
        if (draw > 0.0) {
            const QPolygonF poly = partialPolyline(kRoute, 8, draw);
            QLinearGradient grad(330, 540, 800, 255);
            grad.setColorAt(0.0, QColor(37, 99, 235));
            grad.setColorAt(0.55, QColor(14, 165, 233));
            grad.setColorAt(1.0, QColor(34, 211, 238));

            p.setBrush(Qt::NoBrush);
            // 用三层不同宽度/透明度的同路径叠出"发光"，比模糊滤镜便宜且稳定
            p.setPen(QPen(rgba(kSkyColor, 0.10), 11.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
            p.setPen(QPen(rgba(kSkyColor, 0.20), 6.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
            p.setPen(QPen(rgba(kSkyColor, 0.42), 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
            p.setPen(QPen(QBrush(grad), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(poly);
        }
    }

    // ---- 9. 光标：沿主干线跑到北京，抵达时散成光点 ----
    {
        const double run = phaseAt(t, 1690, 520);
        if (run > 0.0 && run < 1.0) {
            const QPolygonF trail = partialPolyline(kRoute, 8, run);
            if (trail.size() >= 2) {
                const QPointF head = trail.last();
                // 0–14% 淡入、86%–100% 淡出
                const double a = run < 0.14 ? run / 0.14 : (run > 0.94 ? (1.0 - run) / 0.06 : 1.0);
                p.setPen(Qt::NoPen);
                p.setBrush(rgba(QColor(34, 211, 238), 0.18 * a));
                p.drawEllipse(head, 9.0, 9.0);
                p.setBrush(rgba(QColor(165, 243, 252), 0.55 * a));
                p.drawEllipse(head, 4.2, 4.2);
                p.setBrush(rgba(QColor(236, 254, 255), a));
                p.drawEllipse(head, 1.9, 1.9);
            }
        }
    }

    // ---- 10. 中央 logo：520ms 起弹出，带一圈虚线"计算环" ----
    {
        const double pin = phaseAt(t, 520, 600);
        if (pin > 0.0) {
            const double ringAppear = phaseAt(t, 760, 700);
            p.setBrush(Qt::NoBrush);
            QPen dashed(rgba(kSkyColor, 0.32 * ringAppear), 1.0);
            dashed.setDashPattern({3.0, 5.0});
            p.setPen(dashed);
            p.drawEllipse(QPointF(550, kLogoCenterY), 98.0, 98.0);
            p.setPen(QPen(rgba(kSkyColor, 0.10 * ringAppear), 1.0));
            p.drawEllipse(QPointF(550, kLogoCenterY), 118.0, 118.0);

            // 两圈涟漪：从 logo 边缘向外扩散消失
            const double ripples[] = {700, 880};
            for (double startMs : ripples) {
                const double rp = phaseAt(t, startMs, 1200);
                if (rp <= 0.0 || rp >= 1.0) continue;
                const double r = 66.0 * (0.62 + 1.43 * easeOutCubic(rp));
                const double a = rp < 0.22 ? rp / 0.22 * 0.42 : (1.0 - rp) / 0.78 * 0.42;
                p.setPen(QPen(rgba(kSkyColor, a), 1.0));
                p.drawEllipse(QPointF(550, kLogoCenterY), r, r);
            }

            const double sc = 0.42 + 0.58 * easeOutBack(pin);
            const double dy = -30.0 * (1.0 - easeOutCubic(pin));
            const double alpha = clamp01(pin / 0.62);
            const QSizeF logoSize = QSizeF(kLogoSize, kLogoSize);
            const QPointF center(550, kLogoCenterY + dy);

            p.save();
            p.setOpacity(p.opacity() * alpha);
            const QPixmap logo = makeBrandLogoPixmap(static_cast<int>(kLogoSize));
            p.drawPixmap(QRectF(center.x() - logoSize.width() * sc / 2.0,
                                center.y() - logoSize.height() * sc / 2.0,
                                logoSize.width() * sc, logoSize.height() * sc),
                         logo, QRectF(0, 0, logo.width(), logo.height()));
            p.restore();
        }
    }

    // ---- 11. 品牌名：字距从 8px 收到 1.3px，配合上移淡入 ----
    {
        const double a = phaseAt(t, 900, 700);
        if (a > 0.0) {
            const double e = easeOutCubic(a);
            QFont f(QStringLiteral("Microsoft YaHei UI"));
            f.setPixelSize(33);
            f.setWeight(QFont::ExtraBold);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 8.0 - 6.7 * e);
            p.setFont(f);
            p.setPen(rgba(QColor(248, 250, 252), a));
            p.drawText(QRectF(0, kBrandCenterY - 24.0 + 10.0 * (1.0 - e), kW, 48.0),
                       Qt::AlignCenter, QStringLiteral("智游 · TravelAI"));
        }
    }

    // ---- 12. 副标题 ----
    {
        const double a = phaseAt(t, 1150, 560);
        if (a > 0.0) {
            const double e = easeOutCubic(a);
            QFont f(QStringLiteral("Microsoft YaHei UI"));
            f.setPixelSize(11.5);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 3.9);
            p.setFont(f);
            p.setPen(rgba(kDimColor, a));
            p.drawText(QRectF(0, kSubtitleCenterY - 12.0 + 10.0 * (1.0 - e), kW, 24.0),
                       Qt::AlignCenter, QStringLiteral("全流程智能出行平台"));
        }
    }

    // ---- 13. 三个能力胶囊 ----
    {
        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(11.5);
        const QFontMetricsF fm(f);
        const QStringList texts{QStringLiteral("AI 规划路线"), QStringLiteral("471 个真实景点"),
                                QStringLiteral("自研最短路 · TSP")};
        const double starts[] = {1340, 1450, 1560};
        const double padX = 13.0;
        const double gap = 10.0;
        const double height = 27.0;

        double total = 0.0;
        for (const QString& s : texts) total += fm.horizontalAdvance(s) + padX * 2.0;
        total += gap * (texts.size() - 1);

        double x = (kW - total) / 2.0;
        for (int i = 0; i < texts.size(); ++i) {
            const double w = fm.horizontalAdvance(texts[i]) + padX * 2.0;
            const double a = phaseAt(t, starts[i], 480);
            if (a > 0.0) {
                const double e = easeOutCubic(a);
                const QRectF rect(x, kChipsCenterY - height / 2.0 + 10.0 * (1.0 - e), w, height);
                drawChip(p, rect, texts[i], a, f);
            }
            x += w + gap;
        }
    }

    // ---- 14. 进度条：中线居中（设计稿用负 margin 也正是为了避开动画覆盖 transform） ----
    {
        const double a = phaseAt(t, 1230, 420);
        if (a > 0.0) {
            const double e = easeOutCubic(a);
            const double x = (kW - kProgressWidth) / 2.0;
            const double y = kProgressTop + 8.0 * (1.0 - e);
            const QRectF track(x, y, kProgressWidth, 3.0);

            p.setPen(Qt::NoPen);
            p.setBrush(rgba(kDimColor, 0.20 * a));
            p.drawRoundedRect(track, 1.5, 1.5);

            // 填充：1230ms 起、2210ms 走完，指数缓出（越到后面越慢，等待感更自然）
            const double k = clamp01((t - 1230.0) / (2210.0 - 1230.0));
            const double fill = 1.0 - std::pow(1.0 - k, 2.2);
            if (fill > 0.0) {
                const QRectF bar(x, y, kProgressWidth * fill, 3.0);
                QLinearGradient grad(x, y, x + kProgressWidth, y);
                grad.setColorAt(0.0, QColor(37, 99, 235));
                grad.setColorAt(0.55, QColor(14, 165, 233));
                grad.setColorAt(1.0, QColor(34, 211, 238));
                p.setBrush(rgba(QColor(56, 189, 248), 0.28 * a));
                p.drawRoundedRect(bar.adjusted(-1.5, -2.0, 1.5, 2.0), 3.0, 3.0);
                p.setBrush(grad);
                p.drawRoundedRect(bar, 1.5, 1.5);
            }

            // 状态文案 + 百分比
            QFont f(QStringLiteral("Microsoft YaHei UI"));
            f.setPixelSize(11);
            p.setFont(f);
            const char* status = "AI 正在读取景点路网…";
            if (t >= 2160) status = "准备就绪";
            else if (t >= 1900) status = "选定 1 条 · 7 段 · 最短";
            else if (t >= 1580) status = "比较 12 条候选路径";

            const QRectF line(x, y + 12.0, kProgressWidth, 16.0);
            p.setPen(rgba(QColor(100, 116, 139), a));
            p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(status));
            p.setPen(rgba(kDimColor, a));
            p.drawText(line, Qt::AlignRight | Qt::AlignVCenter,
                       QStringLiteral("%1%").arg(qRound(fill * 100.0)));
        }
    }

    // ---- 15. 角落标识 ----
    {
        const double a = phaseAt(t, 1250, 620);
        if (a > 0.0) {
            QFont f(QStringLiteral("Microsoft YaHei UI"));
            f.setPixelSize(10.5);
            f.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
            p.setFont(f);
            p.setPen(rgba(QColor(100, 118, 148), a));
            p.drawText(QPointF(34, kCornerBaseline), QStringLiteral("C++17 · Qt 6 · 全自研数据结构"));
            p.drawText(QRectF(0, kCornerBaseline - 14.0, kW - 34.0, 20.0),
                       Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("v1.0"));
        }
    }
}

}  // namespace travel::ui
