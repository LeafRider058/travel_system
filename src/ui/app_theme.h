// src/ui/app_theme.h
// 全局视觉底座：「深海 → 极光」配色 + 一套统一的卡片 / 控件规范。
//
// 设计意图（为什么长这样）：
//   1. 品牌色来自开屏动画——深海蓝打底、极光青绿收尾，暖砂金只用于评分与热度，
//      让「AI + 旅行」这件事在颜色上先立住，而不是套一个通用后台模板；
//   2. 浅色画布 + 白色浮起卡片 + 发丝级描边（#E7EDF6）+ 低透明度投影，
//      三件套一起用，卡片才有「浮在纸上」的层次，而不是一圈灰边框；
//   3. 所有颜色、圆角、字号都写成 token，页面只能引用、不许自己调色，
//      否则每个页面手写一遍 QSS 就会重新变成七种蓝、五种灰。
#pragma once

#include <QColor>
#include <QDir>
#include <QFont>
#include <QGraphicsDropShadowEffect>
#include <QLabel>
#include <QLayout>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRadialGradient>
#include <QString>
#include <QWidget>

#include <algorithm>

namespace travel::ui {

// ---------------------------------------------------------------------------
// 设计 token
//
// 注意：这里是 `inline const char*` 而不是 `inline constexpr const char*`——
// 刻意留成可改的变量，主题系统（theme.h）在切换浅色 / 深色时会整体改写它们，
// 所有引用点（QString::fromUtf8(ink::kTitle)）写法一字不用动就能跟着变。
//
// 浅色底刻意不做纯白：
//   画布 #EBF0F8（灰蓝）→ 卡片 #F9FBFE（近白但不是纯白）→ 内嵌块 #F2F6FC，
//   层次靠「描边 + 投影」拉开，而不是靠亮度差。大面积纯白在屏幕上会反光刺眼，
//   尤其在投影仪 / 夜间灯光下；近白配灰蓝画布，观感安静很多。
// ---------------------------------------------------------------------------
namespace ink {
inline const char* kTitle = "#152238";  // 页面 / 卡片标题
inline const char* kBody = "#3B4D69";   // 正文
inline const char* kMuted = "#687A9A";  // 次要说明
inline const char* kFaint = "#96A6BC";  // 最弱一级（脚注、占位）
}  // namespace ink

namespace line {
inline const char* kHair = "#E1E8F2";        // 卡片描边
inline const char* kHairStrong = "#D0DBEA";  // 输入框描边
}  // namespace line

namespace bg {
inline const char* kCanvas = "#EBF0F8";  // 画布
inline const char* kSurface = "#F9FBFE"; // 卡片
inline const char* kSunken = "#F2F6FC";  // 表头 / 内嵌块
}  // namespace bg

namespace brand {
inline const char* kMain = "#2A5BF7";
inline const char* kDeep = "#1B41D6";
inline const char* kLift = "#4B78FF";
inline const char* kSoft = "#EDF2FF";
inline const char* kCyan = "#0BA5C7";
inline const char* kMint = "#0E9F6E";
inline const char* kMintSoft = "#E9F8F2";
inline const char* kSand = "#E08A0B";
inline const char* kSandSoft = "#FEF6E6";
inline const char* kViolet = "#7C3AED";
inline const char* kVioletSoft = "#F5EEFE";
inline const char* kRose = "#DC2626";
inline const char* kRoseSoft = "#FDEDED";
}  // namespace brand

// 深色底（侧栏 / Hero / 登录左栏）用的三档
// 这三块永远是深底，不随主题变化，因此保持 constexpr。
namespace deep {
inline constexpr const char* kInk = "#071427";
inline constexpr const char* kMid = "#0B1E3E";
inline constexpr const char* kRim = "#122E5C";
}  // namespace deep

// ---------------------------------------------------------------------------
// QSS 需要的小图标资源：箭头、勾选、单选圆点。
// 全部用 QPainter 现画再落盘，避免引入二进制资源、也避免字体符号在不同机器上变形。
// ---------------------------------------------------------------------------
inline QString uiAssetDir() {
    const QString dirPath = QDir::tempPath() + QStringLiteral("/travel_system_ui_assets_v2");
    QDir().mkpath(dirPath);
    return dirPath;
}

inline QString ensureChevronAsset(bool up) {
    const QString filePath = uiAssetDir() + (up ? QStringLiteral("/chevron_up.png")
                                                : QStringLiteral("/chevron_down.png"));
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(QString::fromUtf8(ink::kMuted)), 2.4, Qt::SolidLine, Qt::RoundCap,
                  Qt::RoundJoin));
    QPainterPath path;
    if (up) {
        path.moveTo(8.0, 19.0);
        path.lineTo(16.0, 11.0);
        path.lineTo(24.0, 19.0);
    } else {
        path.moveTo(8.0, 12.0);
        path.lineTo(16.0, 20.0);
        path.lineTo(24.0, 12.0);
    }
    p.drawPath(path);
    p.end();
    pm.save(filePath, "PNG");
    return QDir::fromNativeSeparators(filePath);
}

// 白色勾：放在品牌色方块上
inline QString ensureCheckAsset() {
    const QString filePath = uiAssetDir() + QStringLiteral("/check.png");
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::white, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    path.moveTo(5.5, 12.5);
    path.lineTo(10.0, 17.0);
    path.lineTo(18.5, 7.0);
    p.drawPath(path);
    p.end();
    pm.save(filePath, "PNG");
    return QDir::fromNativeSeparators(filePath);
}

// 品牌色圆点：单选按钮选中态
inline QString ensureDotAsset() {
    const QString filePath = uiAssetDir() + QStringLiteral("/dot.png");
    QPixmap pm(20, 20);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QString::fromUtf8(brand::kMain)));
    p.drawEllipse(QRectF(4.5, 4.5, 11.0, 11.0));
    p.end();
    pm.save(filePath, "PNG");
    return QDir::fromNativeSeparators(filePath);
}

// ---------------------------------------------------------------------------
// 卡片投影：三档高度，默认这一档是「浮起 4px」的柔光，不是硬阴影
// ---------------------------------------------------------------------------
inline void applyCardShadow(QWidget* w, int blur = 26, int offsetY = 8, int alpha = 20) {
    if (!w) return;
    auto* eff = new QGraphicsDropShadowEffect(w);
    eff->setBlurRadius(blur);
    eff->setOffset(0, offsetY);
    eff->setColor(QColor(16, 32, 64, alpha));
    w->setGraphicsEffect(eff);
}

// 轻量档：小卡片、列表项，几乎只看得出「浮起来一点点」
inline void applySoftShadow(QWidget* w) {
    applyCardShadow(w, 16, 3, 14);
}

// ---------------------------------------------------------------------------
// 公共 UI 小工具：颜色线性插值与布局递归清理
// ---------------------------------------------------------------------------
inline QColor mixColor(const QColor& a, const QColor& b, qreal t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * t,
        a.greenF() + (b.greenF() - a.greenF()) * t,
        a.blueF() + (b.blueF() - a.blueF()) * t,
        a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

inline void clearLayoutItems(QLayout* layout) {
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

// ---------------------------------------------------------------------------
// 深色作用域登记钩子
//
// GradientPanel（侧栏 / Hero / 登录左栏）永远是深底自绘，里面的白字、玻璃按钮
// 是按深底设计的：主题换算器绝不能把它们当成「浅底上的深色文字」翻掉。
// theme.cpp 启动时把登记函数挂上来，GradientPanel 构造时自动登记自己——
// 这样以后新增使用点时不会漏标（漏标的后果是深色模式下深底上出现深色字）。
// ---------------------------------------------------------------------------
namespace theme_hook {
// inline 变量：整个程序只有一份，theme.cpp 往里写、GradientPanel 从里读
inline void (*markDarkScope)(QWidget*) = nullptr;
}  // namespace theme_hook

inline void registerDarkScopeWidget(QWidget* w) {
    if (theme_hook::markDarkScope != nullptr && w != nullptr) {
        theme_hook::markDarkScope(w);
    }
}

// ---------------------------------------------------------------------------
// 自绘底板：深海渐变 + 双色极光 + 点阵 + 航线母题
//
// 为什么不用 QSS 渐变：QSS 只能画线性渐变，画不出光晕与航线，做出来永远是
// 一块"廉价的纯色矩形"。这里用 paintEvent 自己画，既能有层次，又不引入图片资源。
// 注意：本类不加 Q_OBJECT（不需要信号槽），因此可以纯头文件内联，不必进 moc。
// ---------------------------------------------------------------------------
class GradientPanel : public QFrame {
public:
    enum class Surface {
        Hero,     // 首页横幅：深海 → 宝蓝 → 青，带航线
        Sidebar,  // 侧栏：更暗、更收，光晕在顶部
        AuthWide  // 登录左栏：竖长比例，光晕铺开
    };

    explicit GradientPanel(Surface surface = Surface::Hero, QWidget* parent = nullptr)
        : QFrame(parent), surface_(surface) {
        setFrameShape(QFrame::NoFrame);
        setAttribute(Qt::WA_StyledBackground, false);
        setAutoFillBackground(false);
        // 登记为深色作用域：本面板及其全部子控件的样式在换算时整块跳过
        registerDarkScopeWidget(this);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const QRectF r = QRectF(rect());
        if (r.isEmpty()) return;

        const bool rounded = surface_ != Surface::AuthWide;
        const qreal radius = surface_ == Surface::Sidebar ? 0.0 : 18.0;

        QPainterPath clip;
        if (rounded && radius > 0.0) {
            clip.addRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
            p.setClipPath(clip);
        }

        // 1) 基底对角渐变
        QLinearGradient base(r.topLeft(), r.bottomRight());
        switch (surface_) {
            case Surface::Hero:
                base.setColorAt(0.00, QColor(QString::fromUtf8(deep::kInk)));
                base.setColorAt(0.34, QColor(QString::fromUtf8(deep::kMid)));
                base.setColorAt(0.62, QColor(30, 84, 196));
                base.setColorAt(1.00, QColor(14, 116, 158));
                break;
            case Surface::Sidebar:
                base.setColorAt(0.00, QColor(4, 13, 27));
                base.setColorAt(0.55, QColor(QString::fromUtf8(deep::kInk)));
                base.setColorAt(1.00, QColor(QString::fromUtf8(deep::kMid)));
                break;
            case Surface::AuthWide:
                base.setColorAt(0.00, QColor(5, 15, 31));
                base.setColorAt(0.45, QColor(9, 27, 55));
                base.setColorAt(0.80, QColor(17, 52, 116));
                base.setColorAt(1.00, QColor(12, 82, 122));
                break;
        }
        p.fillRect(r, base);

        // 2) 极光：两团径向光晕，一青一紫，压得很淡，只做氛围
        auto glow = [&](qreal cx, qreal cy, qreal rr, const QColor& c) {
            QRadialGradient g(QPointF(r.width() * cx, r.height() * cy), r.width() * rr);
            g.setColorAt(0.0, c);
            g.setColorAt(1.0, QColor(c.red(), c.green(), c.blue(), 0));
            p.fillRect(r, g);
        };
        if (surface_ == Surface::Hero) {
            glow(0.80, 0.08, 0.52, QColor(56, 189, 248, 92));
            glow(0.18, 0.96, 0.46, QColor(124, 58, 237, 66));
            glow(0.52, 0.42, 0.34, QColor(255, 255, 255, 22));
        } else if (surface_ == Surface::Sidebar) {
            glow(0.20, 0.02, 0.72, QColor(42, 91, 247, 60));
            glow(0.90, 0.72, 0.55, QColor(11, 165, 199, 26));
        } else {
            glow(0.22, 0.14, 0.80, QColor(42, 91, 247, 74));
            glow(0.86, 0.74, 0.70, QColor(11, 165, 199, 42));
        }

        // 3) 点阵：3% 的白点，细到只提供质感
        const qreal step = surface_ == Surface::Sidebar ? 20.0 : 24.0;
        QPen dotPen(QColor(255, 255, 255, surface_ == Surface::Sidebar ? 14 : 18));
        dotPen.setWidthF(1.2);
        p.setPen(dotPen);
        for (qreal y = step * 0.5; y < r.height(); y += step) {
            for (qreal x = step * 0.5; x < r.width(); x += step) {
                p.drawPoint(QPointF(x, y));
            }
        }

        // 4) 航线母题：与开屏动画同一套语言——节点 + 带拐折的细虚线。
        //    位置刻意压在上方右侧的空白区（文字与按钮都在左侧），
        //    这样它读起来是「一条航线」，而不是撒在文字背后的噪点。
        if (surface_ == Surface::Hero) {
            paintRoute(p, r, QPointF(0.735, 0.10), QPointF(0.985, 0.46), 0.40);
            paintRoute(p, r, QPointF(0.985, 0.46), QPointF(0.905, 0.94), 0.26);
        } else if (surface_ == Surface::AuthWide) {
            // 竖长左栏：正文在上半部分，航线只铺在下半部分的空白里，
            // 不穿过标题与卖点文字
            paintRoute(p, r, QPointF(0.16, 0.97), QPointF(0.94, 0.58), 0.26);
            paintRoute(p, r, QPointF(0.94, 0.58), QPointF(0.52, 0.74), 0.16);
        }

        // 5) 描边：极细的高光边，让深色块不像"剪贴画"
        if (rounded) {
            p.setClipping(false);
            QPen edge(QColor(255, 255, 255, surface_ == Surface::Sidebar ? 18 : 42));
            edge.setWidthF(1.0);
            p.setPen(edge);
            p.setBrush(Qt::NoBrush);
            p.drawPath(clip);
        }
    }

private:
    // 在 [p0,p1] 之间画一条 4 段拐折航线 + 节点光点
    static void paintRoute(QPainter& p, const QRectF& r, const QPointF& p0, const QPointF& p1,
                           qreal alpha) {
        const QPointF a(r.width() * p0.x(), r.height() * p0.y());
        const QPointF b(r.width() * p1.x(), r.height() * p1.y());
        const qreal dx = (b.x() - a.x()) / 4.0;
        const qreal dy = (b.y() - a.y()) / 4.0;
        // 拐折：奇数段在垂直方向拉开一点，形成真实的"转机"路径感
        const qreal kink = qMin(r.width(), r.height()) * 0.055;
        const QPointF pts[5] = {
            a,
            QPointF(a.x() + dx * 1.0, a.y() + dy * 1.0 - kink),
            QPointF(a.x() + dx * 2.0, a.y() + dy * 2.0 + kink * 0.6),
            QPointF(a.x() + dx * 3.0, a.y() + dy * 3.0 - kink * 0.4),
            b,
        };

        QPainterPath path(pts[0]);
        for (int i = 1; i < 5; ++i) path.lineTo(pts[i]);

        QPen line(QColor(255, 255, 255, static_cast<int>(255 * alpha)));
        line.setWidthF(1.4);
        line.setStyle(Qt::DashLine);
        line.setDashPattern({4.0, 5.0});
        line.setCapStyle(Qt::RoundCap);
        p.setBrush(Qt::NoBrush);
        p.setPen(line);
        p.drawPath(path);

        // 节点：内芯 + 外圈光晕，与开屏城市点同构
        for (int i = 0; i < 5; ++i) {
            const qreal rr = (i == 4) ? 3.6 : 2.6;
            QRadialGradient halo(pts[i], rr * 4.0);
            halo.setColorAt(0.0, QColor(255, 255, 255, static_cast<int>(255 * qMin(1.0, alpha * 2.2))));
            halo.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(halo);
            p.drawEllipse(pts[i], rr * 4.0, rr * 4.0);
            p.setBrush(QColor(255, 255, 255, static_cast<int>(255 * qMin(1.0, alpha * 1.9))));
            p.drawEllipse(pts[i], rr, rr);
            p.setBrush(Qt::NoBrush);
        }
    }

    Surface surface_;
};

// ---------------------------------------------------------------------------
// 常用文字 / 徽标样式：页面统一调用，不要再各自写 setStyleSheet
// ---------------------------------------------------------------------------
inline void stylePageTitle(QLabel* label) {
    if (!label) return;
    label->setStyleSheet(QStringLiteral("color:%1; font-size:21px; font-weight:800;"
                                        "background:transparent;")
                             .arg(QString::fromUtf8(ink::kTitle)));
}

inline void styleSectionTitle(QLabel* label) {
    if (!label) return;
    label->setStyleSheet(QStringLiteral("color:%1; font-size:15px; font-weight:800;"
                                        "background:transparent;")
                             .arg(QString::fromUtf8(ink::kTitle)));
}

inline void styleMuted(QLabel* label, int px = 12) {
    if (!label) return;
    label->setStyleSheet(QStringLiteral("color:%1; font-size:%2px; background:transparent;")
                             .arg(QString::fromUtf8(ink::kMuted))
                             .arg(px));
}

// 软胶囊：淡底 + 同色文字，无边框。比"彩色描边胶囊"更安静，也更耐看
inline void styleChip(QLabel* label, const QString& fg, const QString& bg, bool pill = true) {
    if (!label) return;
    label->setStyleSheet(QStringLiteral("color:%1; background:%2; padding:3px 10px;"
                                        "border-radius:%3px; font-size:11.5px; font-weight:700;"
                                        "border:none;")
                             .arg(fg, bg, pill ? QStringLiteral("999") : QStringLiteral("7")));
}

// ---------------------------------------------------------------------------
// 全局样式表
//
// 统一规范（新增样式请只从这几档里取值）：
//   间距  4 / 8 / 12 / 16 / 20 / 24 px（卡片内边距 16–20，卡片间距 14–18）
//   圆角  7（胶囊/小块）/ 9（按钮、输入）/ 12（列表、菜单）/ 16（卡片）/ 18（Hero）
//   字号  11.5（脚注）/ 12.5（次要）/ 13（正文）/ 15（分区标题）/ 21（页面标题）
//   投影  applySoftShadow（列表项）→ applyCardShadow（卡片）→ Hero 专用（更深）
//   动效  见 motion.h：200 / 260 / 320 ms，ease-out / ease-in-out
// ---------------------------------------------------------------------------
inline QString globalStyleSheet() {
    const QString downIcon = ensureChevronAsset(false);
    const QString upIcon = ensureChevronAsset(true);
    const QString checkIcon = ensureCheckAsset();
    const QString dotIcon = ensureDotAsset();

    QString qss = QStringLiteral(R"(
        QMainWindow, QDialog {
            background-color: %CANVAS%;
            color: %TITLE%;
        }
        QWidget {
            font-family: "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI", sans-serif;
            font-size: 13px;
            color: %BODY%;
        }
        QLabel {
            background: transparent;
            color: %BODY%;
        }
        QToolTip {
            background-color: %TITLE%;
            color: #ffffff;
            border: none;
            border-radius: 7px;
            padding: 6px 10px;
            font-size: 12px;
        }

        /* ---- 卡片式分组框：标题浮在卡片上边缘，前面一根品牌色竖条 ---- */
        QGroupBox {
            font-weight: 800;
            font-size: 13.5px;
            color: %TITLE%;
            background-color: %SURFACE%;
            border: 1px solid %HAIR%;
            border-radius: 16px;
            margin-top: 18px;
            padding: 18px 16px 16px 16px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            subcontrol-position: top left;
            left: 4px;
            top: 2px;
            padding: 0px 0px 0px 9px;
            border-left: 3px solid %BRAND%;
            color: %TITLE%;
        }

        /* ---- 按钮：主色用「实底 + 轻微上光」，不做斜向渐变（大面积渐变很廉价） ---- */
        QPushButton {
            background: %BRAND%;
            color: #ffffff;
            border: none;
            border-radius: 9px;
            padding: 9px 18px;
            font-weight: 700;
            font-size: 13px;
            min-height: 18px;
        }
        QPushButton:hover {
            background: %BRAND_LIFT%;
        }
        QPushButton:pressed {
            background: %BRAND_DEEP%;
        }
        QPushButton:disabled {
            background: #E4EAF4;
            color: %FAINT%;
        }
        QPushButton:focus {
            outline: none;
        }
        QPushButton[role="secondary"] {
            background: %SURFACE%;
            color: %BODY%;
            border: 1px solid %HAIRSTRONG%;
        }
        QPushButton[role="secondary"]:hover {
            background: %BRAND_SOFT%;
            color: %BRAND_DEEP%;
            border: 1px solid #C2D2F6;
        }
        QPushButton[role="secondary"]:pressed {
            background: #E2EAFF;
        }
        QPushButton[role="secondary"]:checked {
            background: %BRAND_SOFT%;
            color: %BRAND_DEEP%;
            border: 1px solid %BRAND%;
        }
        QPushButton[role="secondary"]:disabled {
            background: %SUNKEN%;
            color: %FAINT%;
            border: 1px solid %HAIR%;
        }
        QPushButton[role="accent"] {
            background: %MINT%;
        }
        QPushButton[role="accent"]:hover {
            background: #12B67F;
        }
        QPushButton[role="accent"]:pressed {
            background: #0B8659;
        }
        QPushButton[role="purple"] {
            background: %VIOLET%;
        }
        QPushButton[role="purple"]:hover {
            background: #8B5CF6;
        }
        QPushButton[role="purple"]:pressed {
            background: #6D28D9;
        }
        QPushButton[role="ghost"] {
            background: transparent;
            color: %MUTED%;
            border: none;
            padding: 6px 8px;
        }
        QPushButton[role="ghost"]:hover {
            background: %BRAND_SOFT%;
            color: %BRAND_DEEP%;
        }
        QPushButton[role="ghost"]:pressed {
            background: #E2EAFF;
            color: %BRAND_DEEP%;
        }
        QPushButton[role="danger"] {
            background: %ROSE%;
        }
        QPushButton[role="danger"]:hover {
            background: #EF4444;
        }
        QPushButton[role="danger"]:pressed {
            background: #B91C1C;
        }

        /* ---- 输入与选择 ---- */
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QTextEdit, QPlainTextEdit, QTextBrowser {
            background-color: %SURFACE%;
            color: %TITLE%;
            border: 1px solid %HAIRSTRONG%;
            border-radius: 9px;
            padding: 7px 11px;
            selection-background-color: #C7D8FF;
            selection-color: %TITLE%;
        }
        QLineEdit:hover, QComboBox:hover, QSpinBox:hover, QDoubleSpinBox:hover {
            border: 1px solid #A9BCDA;
        }
        /* 聚焦不加粗描边：1.5px 会把内容区挤掉半像素，文字在聚焦瞬间跳一下。
           只换品牌色描边，尺寸不变，视觉上更稳。 */
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus,
        QTextEdit:focus, QPlainTextEdit:focus {
            border: 1px solid %BRAND%;
            background-color: %SURFACE%;
        }
        QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled,
        QTextEdit:disabled, QPlainTextEdit:disabled {
            background-color: %SUNKEN%;
            color: %FAINT%;
            border: 1px solid %HAIR%;
        }
        QComboBox {
            padding-right: 30px;
        }
        QComboBox::drop-down {
            subcontrol-origin: padding;
            subcontrol-position: top right;
            width: 28px;
            border: none;
            background: transparent;
        }
        QComboBox QAbstractItemView {
            background-color: %SURFACE%;
            color: %TITLE%;
            border: 1px solid %HAIR%;
            border-radius: 10px;
            selection-background-color: %BRAND_SOFT%;
            selection-color: %BRAND_DEEP%;
            padding: 5px;
            outline: none;
        }
        QComboBox QAbstractItemView::item {
            min-height: 30px;
            padding: 0px 10px;
            border-radius: 7px;
        }
        QComboBox QAbstractItemView::item:hover {
            background-color: %SUNKEN%;
        }
        QSpinBox, QDoubleSpinBox {
            padding-right: 26px;
        }
        QSpinBox::up-button, QDoubleSpinBox::up-button {
            subcontrol-origin: border;
            subcontrol-position: top right;
            width: 22px;
            border: none;
            border-top-right-radius: 8px;
            background: transparent;
        }
        QSpinBox::down-button, QDoubleSpinBox::down-button {
            subcontrol-origin: border;
            subcontrol-position: bottom right;
            width: 22px;
            border: none;
            border-bottom-right-radius: 8px;
            background: transparent;
        }
        QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
        QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover {
            background: %BRAND_SOFT%;
        }

        /* ---- 勾选 / 单选：16px 圆角方块，选中即品牌色 ---- */
        QCheckBox {
            spacing: 8px;
            color: %BODY%;
            font-weight: 500;
            background: transparent;
        }
        QCheckBox::indicator, QRadioButton::indicator {
            width: 16px;
            height: 16px;
        }
        QCheckBox::indicator:unchecked {
            border: 1.5px solid #B9C8DE;
            border-radius: 5px;
            background: %SURFACE%;
        }
        QCheckBox::indicator:hover {
            border-color: %BRAND%;
        }
        QCheckBox::indicator:checked {
            border: 1.5px solid %BRAND%;
            border-radius: 5px;
            background: %BRAND%;
            image: url("%CHECK%");
        }
        QRadioButton {
            spacing: 8px;
            color: %BODY%;
            background: transparent;
        }
        QRadioButton::indicator:unchecked {
            border: 1.5px solid #B9C8DE;
            border-radius: 9px;
            background: %SURFACE%;
        }
        QRadioButton::indicator:checked {
            border: 1.5px solid %BRAND%;
            border-radius: 9px;
            background: %SURFACE%;
            image: url("%DOT%");
        }

        /* ---- 进度条 ---- */
        QProgressBar {
            background-color: #E8EEF8;
            border: none;
            border-radius: 5px;
            height: 9px;
            text-align: center;
            color: transparent;
            font-size: 1px;
        }
        QProgressBar::chunk {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                                        stop:0 %BRAND%, stop:1 %CYAN%);
            border-radius: 5px;
        }

        /* ---- 滑块 ---- */
        QSlider::groove:horizontal {
            height: 5px;
            background: #E2E9F4;
            border-radius: 3px;
        }
        QSlider::sub-page:horizontal {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                                        stop:0 %BRAND%, stop:1 %CYAN%);
            border-radius: 3px;
        }
        QSlider::handle:horizontal {
            background: %SURFACE%;
            border: 2.5px solid %BRAND%;
            width: 15px;
            height: 15px;
            margin: -6px 0;
            border-radius: 8px;
        }
        QSlider::handle:horizontal:hover {
            border-color: %BRAND_DEEP%;
            background: %BRAND_SOFT%;
        }

        /* ---- 表格与列表 ---- */
        QTableWidget, QListWidget {
            background-color: %SURFACE%;
            color: %BODY%;
            border: 1px solid %HAIR%;
            border-radius: 12px;
            gridline-color: #F1F5FC;
            alternate-background-color: #FBFCFE;
            outline: none;
        }
        QTableWidget::item, QListWidget::item {
            padding: 8px 10px;
            color: %BODY%;
            border: none;
        }
        QTableWidget::item:hover, QListWidget::item:hover {
            background-color: %SUNKEN%;
        }
        QTableWidget::item:selected, QListWidget::item:selected {
            background-color: %BRAND_SOFT%;
            color: %BRAND_DEEP%;
            font-weight: 600;
        }
        /* 列表行做成圆角“胶囊行”：悬停 / 选中的高亮块不贴边，层次更清楚；
           表格保持直角，否则单元格之间会出现缺口。 */
        QListWidget {
            padding: 4px;
        }
        QListWidget::item {
            border-radius: 8px;
            margin: 1px 2px;
        }
        QHeaderView::section {
            background-color: %SUNKEN%;
            color: %MUTED%;
            font-weight: 700;
            font-size: 11.5px;
            padding: 10px 10px;
            border: none;
            border-bottom: 1px solid %HAIR%;
        }
        QTableCornerButton::section {
            background-color: %SUNKEN%;
            border: none;
        }

        /* ---- 标签页：实底品牌胶囊，未选中是"安静的低饱和块" ---- */
        QTabWidget::pane {
            border: none;
            background: transparent;
            top: 6px;
        }
        QTabBar::tab {
            background-color: #EDF2FB;
            color: %MUTED%;
            padding: 9px 18px;
            margin-right: 6px;
            margin-bottom: 4px;
            border-radius: 9px;
            font-weight: 600;
            font-size: 13px;
        }
        QTabBar::tab:hover {
            background-color: #E0E9FA;
            color: %BRAND_DEEP%;
        }
        QTabBar::tab:selected {
            background-color: %BRAND%;
            color: #ffffff;
            font-weight: 700;
        }

        /* ---- 分隔条、滚动区、滚动条 ---- */
        QSplitter::handle {
            background-color: transparent;
            width: 10px;
            height: 10px;
        }
        QSplitter::handle:hover {
            background-color: #E2E9F4;
        }
        QScrollArea {
            background: transparent;
            border: none;
        }
        QScrollBar:vertical {
            background: transparent;
            width: 9px;
            margin: 2px;
        }
        QScrollBar::handle:vertical {
            background: #CFDAEB;
            border-radius: 4px;
            min-height: 30px;
        }
        QScrollBar::handle:vertical:hover {
            background: #A9BBD6;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            height: 0px;
            width: 0px;
        }
        QScrollBar::add-page, QScrollBar::sub-page {
            background: transparent;
        }
        QScrollBar:horizontal {
            background: transparent;
            height: 9px;
            margin: 2px;
        }
        QScrollBar::handle:horizontal {
            background: #CFDAEB;
            border-radius: 4px;
            min-width: 30px;
        }
        QScrollBar::handle:horizontal:hover {
            background: #A9BBD6;
        }
        QStatusBar {
            background: %SURFACE%;
            color: %MUTED%;
            border-top: 1px solid %HAIR%;
        }
        QMenu {
            background: %SURFACE%;
            border: 1px solid %HAIR%;
            border-radius: 10px;
            padding: 6px;
        }
        QMenu::item {
            padding: 7px 22px 7px 14px;
            border-radius: 7px;
        }
        QMenu::item:selected {
            background: %BRAND_SOFT%;
            color: %BRAND_DEEP%;
        }
    )");

    // 一次性替换 token，避免上面的长字符串里到处写重复色值
    struct Token {
        const char* key;
        const char* value;
    };
    const QString dotHex = QString::fromUtf8(brand::kMain);
    const Token tokens[] = {
        {"%CANVAS%", bg::kCanvas},
        {"%SURFACE%", bg::kSurface},
        {"%SUNKEN%", bg::kSunken},
        {"%TITLE%", ink::kTitle},
        {"%BODY%", ink::kBody},
        {"%MUTED%", ink::kMuted},
        {"%FAINT%", ink::kFaint},
        {"%HAIR%", line::kHair},
        {"%HAIRSTRONG%", line::kHairStrong},
        {"%BRAND%", brand::kMain},
        {"%BRAND_DEEP%", brand::kDeep},
        {"%BRAND_LIFT%", brand::kLift},
        {"%BRAND_SOFT%", brand::kSoft},
        {"%CYAN%", brand::kCyan},
        {"%MINT%", brand::kMint},
        {"%VIOLET%", brand::kViolet},
        {"%ROSE%", brand::kRose},
    };
    for (const auto& t : tokens) {
        qss.replace(QString::fromUtf8(t.key), QString::fromUtf8(t.value));
    }
    qss.replace(QStringLiteral("%CHECK%"), checkIcon);
    qss.replace(QStringLiteral("%DOT%"), dotIcon);
    Q_UNUSED(dotHex);

    // 箭头图标（放最后，避免路径里的 % 被 token 替换误伤）
    qss += QStringLiteral(
               "QComboBox::down-arrow { image: url(\"%1\"); width: 13px; height: 13px; }"
               "QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(\"%2\"); width: 10px; height: 10px; }"
               "QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(\"%1\"); width: 10px; height: 10px; }")
               .arg(downIcon, upIcon);
    return qss;
}

}  // namespace travel::ui
