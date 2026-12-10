// src/ui/map_view.cpp
// 高德真实平面图 / 卫星图 + 精确 WGS-84->GCJ-02 火星坐标纠偏 + 高德纯路网骨架 1:1 贴路渲染
#include "map_view.h"

#include "theme.h"

#include "map_landuse_extractor.h"
#include "map_quality.h"
#include "map_tiles.h"

#include <QBrush>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QFrame>
#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSceneHoverEvent>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>
#include <map>
#include <utility>
#include <vector>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <string>

using travel::ui::latLonToFracTileXY;
using travel::ui::siteGeoFor;
using travel::ui::wgs84ToGcj02;
using travel::ui::LocalTileLayer;
using travel::ui::MapStyle;
using travel::ui::ThemeManager;
using travel::ui::mapSkin;
using travel::ui::pruneTileCacheIfNeeded;
using travel::ui::tileCachePath;
using travel::ui::chooseTileZoom;
using travel::ui::kVectorZoomMin;

namespace {

constexpr int kNodeRole = 0;
constexpr int kFacilityRole = 1;
constexpr double kPi = 3.14159265358979323846;
constexpr int kGridX = 4;  // 4x3 紧凑高清真实视口（1024x768）
constexpr int kGridY = 3;

enum class FacilityIconKind {
    Restroom,
    Dining,
    Cafe,
    Shop,
    Parking,
    Medical,
    Library,
    Courier,
    Transit,
    Other
};

struct FacilityVisualMeta {
    FacilityIconKind icon = FacilityIconKind::Other;
    QColor color = QColor(2, 132, 199);
    QString badgeGlyph;
    QString categoryLabel;
    QString openHours;
    QString serviceHint;
};

FacilityVisualMeta classifyFacility(const QString& name, const QString& rawCategory) {
    const QString text = rawCategory + QStringLiteral(" ") + name;
    FacilityVisualMeta m;
    if (text.contains(QStringLiteral("洗手间")) || text.contains(QStringLiteral("卫生间")) ||
        text.contains(QStringLiteral("厕所"))) {
        m.icon = FacilityIconKind::Restroom;
        m.color = QColor(8, 145, 178);
        m.badgeGlyph = QStringLiteral("WC");
        m.categoryLabel = QStringLiteral("公共洗手间");
        m.openHours = QStringLiteral("开放时间：全天 24 小时免费开放");
        m.serviceHint = QStringLiteral("配套服务：无障碍通道 · 洁净洗手台 · 应急呼叫");
    } else if (text.contains(QStringLiteral("食堂")) || text.contains(QStringLiteral("餐厅")) ||
               text.contains(QStringLiteral("饭店")) || text.contains(QStringLiteral("面馆")) ||
               text.contains(QStringLiteral("小吃")) || text.contains(QStringLiteral("素食")) ||
               text.contains(QStringLiteral("素斋")) || text.contains(QStringLiteral("烧烤")) ||
               text.contains(QStringLiteral("快餐")) || text.contains(QStringLiteral("夜宵"))) {
        m.icon = FacilityIconKind::Dining;
        m.color = QColor(234, 88, 12);
        m.badgeGlyph = QStringLiteral("餐");
        m.categoryLabel = QStringLiteral("餐饮美食");
        m.openHours = QStringLiteral("营业时间：07:00 - 21:30");
        m.serviceHint = QStringLiteral("配套服务：支持扫码/校园卡 · 堂食与打包 · 饮用水供应");
    } else if (text.contains(QStringLiteral("咖啡")) || text.contains(QStringLiteral("茶室")) ||
               text.contains(QStringLiteral("茶饮")) || text.contains(QStringLiteral("烘焙"))) {
        m.icon = FacilityIconKind::Cafe;
        m.color = QColor(146, 64, 14);
        m.badgeGlyph = QStringLiteral("咖");
        m.categoryLabel = QStringLiteral("咖啡茶饮");
        m.openHours = QStringLiteral("营业时间：08:30 - 22:00");
        m.serviceHint = QStringLiteral("配套服务：休闲座椅 · 免费 Wi-Fi · 电源插座");
    } else if (text.contains(QStringLiteral("停车")) || text.contains(QStringLiteral("车库")) ||
               text.contains(QStringLiteral("车棚"))) {
        m.icon = FacilityIconKind::Parking;
        m.color = QColor(37, 99, 235);
        m.badgeGlyph = QStringLiteral("P");
        m.categoryLabel = QStringLiteral("停车场");
        m.openHours = QStringLiteral("开放时间：全天 24 小时智能道闸");
        m.serviceHint = QStringLiteral("配套服务：车牌自动识别 · 新能源充电位 · 引导指示");
    } else if (text.contains(QStringLiteral("医务")) || text.contains(QStringLiteral("医疗")) ||
               text.contains(QStringLiteral("医院")) || text.contains(QStringLiteral("急救")) ||
               text.contains(QStringLiteral("药房")) || text.contains(QStringLiteral("健康")) ||
               text.contains(QStringLiteral("母婴"))) {
        m.icon = FacilityIconKind::Medical;
        m.color = QColor(220, 38, 38);
        m.badgeGlyph = QStringLiteral("+");
        m.categoryLabel = QStringLiteral("医疗急救");
        m.openHours = QStringLiteral("服务时间：08:00 - 22:00（急诊 24 小时值守）");
        m.serviceHint = QStringLiteral("配套服务：AED 急救设备 · 常用外伤药品 · 临时休整床位");
    } else if (text.contains(QStringLiteral("超市")) || text.contains(QStringLiteral("便利店")) ||
               text.contains(QStringLiteral("商店")) || text.contains(QStringLiteral("文创")) ||
               text.contains(QStringLiteral("纪念品")) || text.contains(QStringLiteral("特产")) ||
               text.contains(QStringLiteral("山货")) || text.contains(QStringLiteral("补给")) ||
               text.contains(QStringLiteral("售货")) || text.contains(QStringLiteral("报刊")) ||
               text.contains(QStringLiteral("minimart")) || text.contains(QStringLiteral("商亭"))) {
        m.icon = FacilityIconKind::Shop;
        m.color = QColor(124, 58, 237);
        m.badgeGlyph = QStringLiteral("购");
        m.categoryLabel = QStringLiteral("商店便利");
        m.openHours = QStringLiteral("营业时间：08:00 - 22:30");
        m.serviceHint = QStringLiteral("配套服务：饮品零食补给 · 文创纪念品 · 共享充电宝");
    } else if (text.contains(QStringLiteral("图书")) || text.contains(QStringLiteral("阅览")) ||
               text.contains(QStringLiteral("书屋")) || text.contains(QStringLiteral("书吧")) ||
               text.contains(QStringLiteral("自习")) || text.contains(QStringLiteral("文献")) ||
               text.contains(QStringLiteral("期刊")) || text.contains(QStringLiteral("导览厅"))) {
        m.icon = FacilityIconKind::Library;
        m.color = QColor(67, 56, 202);
        m.badgeGlyph = QStringLiteral("书");
        m.categoryLabel = QStringLiteral("阅览空间");
        m.openHours = QStringLiteral("开放时间：08:00 - 22:00");
        m.serviceHint = QStringLiteral("配套服务：安静阅读区 · 资料查询 · 免费饮水");
    } else if (text.contains(QStringLiteral("快递")) || text.contains(QStringLiteral("驿站")) ||
               text.contains(QStringLiteral("寄存")) || text.contains(QStringLiteral("邮政")) ||
               text.contains(QStringLiteral("储物")) || text.contains(QStringLiteral("包裹")) ||
               text.contains(QStringLiteral("失物"))) {
        m.icon = FacilityIconKind::Courier;
        m.color = QColor(217, 119, 6);
        m.badgeGlyph = QStringLiteral("寄");
        m.categoryLabel = QStringLiteral("快递寄存");
        m.openHours = QStringLiteral("服务时间：08:30 - 20:30（自助柜 24 小时）");
        m.serviceHint = QStringLiteral("配套服务：自助扫码存取 · 行李暂存 · 快递收寄");
    } else if (text.contains(QStringLiteral("观光车")) || text.contains(QStringLiteral("车站")) ||
               text.contains(QStringLiteral("索道")) || text.contains(QStringLiteral("码头"))) {
        m.icon = FacilityIconKind::Transit;
        m.color = QColor(5, 150, 105);
        m.badgeGlyph = QStringLiteral("车");
        m.categoryLabel = QStringLiteral("交通接驳");
        m.openHours = QStringLiteral("运营时间：07:30 - 18:30（高峰 5-10 分钟/班）");
        m.serviceHint = QStringLiteral("配套服务：景区接驳乘车点 · 线路指引 · 候车遮阳棚");
    } else {
        m.icon = FacilityIconKind::Other;
        m.color = QColor(2, 132, 199);
        m.badgeGlyph = QStringLiteral("服");
        m.categoryLabel = rawCategory.isEmpty() ? QStringLiteral("服务设施") : rawCategory;
        m.openHours = QStringLiteral("开放时间：08:00 - 21:00");
        m.serviceHint = QStringLiteral("配套服务：游客便民服务点 · 咨询与补给");
    }
    return m;
}

// 高德平面图基础设施矢量图标图元：
// 启用 ItemIgnoresTransformations，缩放和平移时自动保持恒定像素尺寸，零重建、高帧率。
class FacilityMarkerItem final : public QGraphicsItem {
public:
    FacilityMarkerItem(int nodeId, const QString& name, const FacilityVisualMeta& meta)
        : nodeId_(nodeId), meta_(meta) {
        setFlag(QGraphicsItem::ItemIgnoresTransformations, true);
        setAcceptHoverEvents(true);
        setCursor(Qt::PointingHandCursor);
        setZValue(4.2);
        setData(kNodeRole, nodeId);
        setData(kFacilityRole, nodeId);
        setToolTip(QStringLiteral("%1（%2）\n点击查看详细信息").arg(name, meta.categoryLabel));
    }

    int nodeId() const { return nodeId_; }
    void setSelectedMarker(bool on) {
        if (selected_ == on) return;
        selected_ = on;
        setZValue(selected_ ? 6.5 : 4.2);
        update();
    }

    QRectF boundingRect() const override { return QRectF(-16.0, -16.0, 32.0, 32.0); }

    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override {
        Q_UNUSED(option);
        Q_UNUSED(widget);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::TextAntialiasing, true);

        const double scale = selected_ ? 1.18 : (hovered_ ? 1.10 : 1.0);
        if (std::fabs(scale - 1.0) > 1e-3) {
            painter->scale(scale, scale);
        }

        // 选中光环
        if (selected_) {
            painter->setPen(Qt::NoPen);
            QColor halo = meta_.color;
            halo.setAlpha(72);
            painter->setBrush(halo);
            painter->drawEllipse(QPointF(0.0, 0.0), 13.5, 13.5);
        }

        // 底部柔和阴影
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(15, 23, 42, 48));
        painter->drawEllipse(QPointF(0.0, 1.5), 9.8, 9.8);

        // 白色外描边 + 分类彩色圆底（高德地图 POI 图标样式）
        painter->setPen(QPen(QColor(255, 255, 255), 1.9));
        painter->setBrush(meta_.color);
        painter->drawEllipse(QPointF(0.0, 0.0), 9.2, 9.2);

        // 内部矢量图标（白色）
        painter->setPen(QPen(QColor(255, 255, 255), 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        switch (meta_.icon) {
            case FacilityIconKind::Restroom: {
                QFont f(QStringLiteral("Segoe UI"));
                f.setPixelSize(8);
                f.setWeight(QFont::Bold);
                painter->setFont(f);
                painter->drawText(QRectF(-9, -8, 18, 16), Qt::AlignCenter, QStringLiteral("WC"));
                break;
            }
            case FacilityIconKind::Parking: {
                QFont f(QStringLiteral("Segoe UI"));
                f.setPixelSize(11);
                f.setWeight(QFont::ExtraBold);
                painter->setFont(f);
                painter->drawText(QRectF(-9, -9, 18, 18), Qt::AlignCenter, QStringLiteral("P"));
                break;
            }
            case FacilityIconKind::Medical: {
                painter->setPen(Qt::NoPen);
                painter->setBrush(QColor(255, 255, 255));
                painter->drawRoundedRect(QRectF(-1.5, -5.0, 3.0, 10.0), 0.7, 0.7);
                painter->drawRoundedRect(QRectF(-5.0, -1.5, 10.0, 3.0), 0.7, 0.7);
                break;
            }
            case FacilityIconKind::Dining: {
                // 左侧餐叉 + 右侧餐勺
                painter->drawLine(QPointF(-2.8, -4.5), QPointF(-2.8, 4.5));
                painter->drawLine(QPointF(-4.4, -4.5), QPointF(-4.4, -1.2));
                painter->drawLine(QPointF(-1.2, -4.5), QPointF(-1.2, -1.2));
                painter->drawLine(QPointF(-4.4, -1.2), QPointF(-1.2, -1.2));
                painter->drawLine(QPointF(2.8, -0.5), QPointF(2.8, 4.5));
                painter->setBrush(QColor(255, 255, 255));
                painter->drawEllipse(QPointF(2.8, -2.8), 1.9, 2.2);
                break;
            }
            case FacilityIconKind::Cafe: {
                // 咖啡杯 + 杯柄 + 杯碟
                painter->drawRoundedRect(QRectF(-4.2, -2.5, 6.2, 5.4), 1.2, 1.2);
                painter->drawArc(QRectF(0.8, -1.6, 3.2, 3.4), -90 * 16, 180 * 16);
                painter->drawLine(QPointF(-4.8, 4.1), QPointF(3.2, 4.1));
                break;
            }
            case FacilityIconKind::Shop: {
                // 购物袋 + 提手
                painter->drawRoundedRect(QRectF(-4.2, -1.6, 8.4, 6.0), 1.1, 1.1);
                painter->drawArc(QRectF(-2.3, -4.5, 4.6, 5.0), 0, 180 * 16);
                break;
            }
            case FacilityIconKind::Library: {
                // 翻开的书本
                painter->drawLine(QPointF(0.0, -3.5), QPointF(0.0, 4.0));
                painter->drawLine(QPointF(0.0, -3.5), QPointF(-4.6, -2.6));
                painter->drawLine(QPointF(-4.6, -2.6), QPointF(-4.6, 3.4));
                painter->drawLine(QPointF(-4.6, 3.4), QPointF(0.0, 4.0));
                painter->drawLine(QPointF(0.0, -3.5), QPointF(4.6, -2.6));
                painter->drawLine(QPointF(4.6, -2.6), QPointF(4.6, 3.4));
                painter->drawLine(QPointF(4.6, 3.4), QPointF(0.0, 4.0));
                break;
            }
            case FacilityIconKind::Courier: {
                // 包裹箱
                painter->drawRoundedRect(QRectF(-4.4, -3.6, 8.8, 7.2), 1.0, 1.0);
                painter->drawLine(QPointF(-4.4, -0.8), QPointF(4.4, -0.8));
                painter->drawLine(QPointF(0.0, -3.6), QPointF(0.0, -0.8));
                break;
            }
            case FacilityIconKind::Transit: {
                // 观光巴士
                painter->drawRoundedRect(QRectF(-4.2, -4.2, 8.4, 7.2), 1.4, 1.4);
                painter->drawLine(QPointF(-4.0, -0.4), QPointF(4.0, -0.4));
                painter->setBrush(QColor(255, 255, 255));
                painter->drawEllipse(QPointF(-2.3, 1.4), 0.8, 0.8);
                painter->drawEllipse(QPointF(2.3, 1.4), 0.8, 0.8);
                break;
            }
            case FacilityIconKind::Other:
            default: {
                QPolygonF diamond;
                diamond << QPointF(0.0, -4.6) << QPointF(4.2, 0.0)
                        << QPointF(0.0, 4.6) << QPointF(-4.2, 0.0);
                painter->setBrush(QColor(255, 255, 255));
                painter->drawPolygon(diamond);
                break;
            }
        }
        painter->restore();
    }

protected:
    void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override {
        Q_UNUSED(event);
        hovered_ = true;
        update();
    }
    void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override {
        Q_UNUSED(event);
        hovered_ = false;
        update();
    }

private:
    int nodeId_ = -1;
    FacilityVisualMeta meta_;
    bool hovered_ = false;
    bool selected_ = false;
};

// 占位图判定、层级夹取与折线平滑都在 map_quality.h（纯函数，可单测）。
// 高德影像在大多数区域只到 z18，z19 起返回「此区域无卫星图」占位图。
using travel::ui::clampRasterZoom;
using travel::ui::isPlaceholderTile;

QPointF mapPoint(double x, double y) { return QPointF(x, -y); }

// 适配高德纯地名标注瓦片（style=8&ltype=4），使其与平面图其他标志视觉风格高度统一：
// - 浅色皮肤：文字统一为 MapStyle::labelText (30,41,59)，描边统一为柔和白光晕，
//   彩色小图标适度柔化饱和度，融入高德 2D 平面图整体清爽克制的视觉体系；
// - 深色皮肤：文字统一为深色皮肤 labelText (216,225,239)，描边融入深蓝底色 (16,23,36)。
QImage adaptPoiLabelForTheme(const QImage& src) {
    if (src.isNull()) return src;
    QImage out = (src.format() == QImage::Format_ARGB32)
                     ? src.copy()
                     : src.convertToFormat(QImage::Format_ARGB32);
    const bool dark = MapStyle::darkSkin;
    const QColor fg = dark ? QColor(216, 225, 239) : QColor(30, 41, 59);
    const QColor halo = dark ? QColor(16, 23, 36) : QColor(255, 255, 255);
    const int w = out.width();
    const int h = out.height();
    for (int y = 0; y < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb px = row[x];
            const int a = qAlpha(px);
            if (a < 16) continue;
            const int r = qRed(px);
            const int g = qGreen(px);
            const int b = qBlue(px);
            const int mx = std::max({r, g, b});
            const int mn = std::min({r, g, b});
            if ((mx - mn) <= 38) {
                // 低饱和度灰阶像素（文字芯线与描边）：统一映射到平面图字体色与柔和光晕色
                const int lum = (r * 30 + g * 59 + b * 11) / 100;
                if (lum >= 175) {
                    row[x] = qRgba(fg.red(), fg.green(), fg.blue(), a);
                } else if (lum <= 115) {
                    const int haloA = dark ? static_cast<int>(a * 0.90) : static_cast<int>(a * 0.86);
                    row[x] = qRgba(halo.red(), halo.green(), halo.blue(), std::clamp(haloA, 0, 255));
                } else {
                    const double t = static_cast<double>(lum - 115) / 60.0;
                    const int nr = static_cast<int>(halo.red() * (1.0 - t) + fg.red() * t);
                    const int ng = static_cast<int>(halo.green() * (1.0 - t) + fg.green() * t);
                    const int nb = static_cast<int>(halo.blue() * (1.0 - t) + fg.blue() * t);
                    row[x] = qRgba(nr, ng, nb, a);
                }
            } else {
                // 彩色小图标：温和降饱和 25% 以贴合平面图低饱和现代配色，避免突兀刺眼
                const int gray = (r * 30 + g * 59 + b * 11) / 100;
                const int nr = static_cast<int>(r * 0.75 + gray * 0.25);
                const int ng = static_cast<int>(g * 0.75 + gray * 0.25);
                const int nb = static_cast<int>(b * 0.75 + gray * 0.25);
                row[x] = qRgba(nr, ng, nb, static_cast<int>(a * 0.92));
            }
        }
    }
    return out;
}

QPainterPath makePinPath(double radius) {
    QPainterPath p;
    const double cy = -radius * 1.45;
    p.moveTo(0, 0);
    p.cubicTo(-radius * 0.95, -radius * 0.65, -radius, cy + radius * 0.35, -radius, cy);
    p.arcTo(-radius, cy - radius, radius * 2.0, radius * 2.0, 180.0, -180.0);
    p.cubicTo(radius, cy + radius * 0.35, radius * 0.95, -radius * 0.65, 0, 0);
    p.closeSubpath();
    return p;
}

}  // namespace

MapView::MapView(QWidget* parent) : QGraphicsView(parent) {
    scene_ = new QGraphicsScene(this);
    net_ = new QNetworkAccessManager(this);
    setScene(scene_);
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setRenderHint(QPainter::SmoothPixmapTransform, true);
    // 不用 ScrollHandDrag：它会在按下瞬间就开始平移，和「点击选点」抢手势。
    // 改为 NoDrag + 自己实现平移，按下不判点，拖动超过阈值才平移，抬起才决定是否选点。
    setDragMode(QGraphicsView::NoDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setBackgroundBrush(mapSkin(QColor(236, 241, 236)));
    setMinimumSize(620, 520);
    viewport()->setCursor(Qt::OpenHandCursor);
    initFacilityCard();

    // 主题切换后整张图要重画：底图色是自绘的，不受 QSS 换算器覆盖
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &MapView::applyTheme);
}

void MapView::initFacilityCard() {
    facilityCard_ = new QFrame(this);
    facilityCard_->setObjectName(QStringLiteral("FacilityDetailCard"));
    facilityCard_->setFixedWidth(310);
    facilityCard_->hide();

    auto* root = new QVBoxLayout(facilityCard_);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(8);

    auto* header = new QHBoxLayout();
    header->setSpacing(10);

    facIconBadge_ = new QLabel(facilityCard_);
    facIconBadge_->setFixedSize(34, 34);
    facIconBadge_->setAlignment(Qt::AlignCenter);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    titleCol->setContentsMargins(0, 0, 0, 0);

    auto* titleRow = new QHBoxLayout();
    titleRow->setSpacing(6);
    facTitleLabel_ = new QLabel(facilityCard_);
    facTitleLabel_->setWordWrap(true);
    facCategoryBadge_ = new QLabel(facilityCard_);
    facCategoryBadge_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    titleRow->addWidget(facTitleLabel_, 1);
    titleRow->addWidget(facCategoryBadge_, 0, Qt::AlignTop);

    facMetaLabel_ = new QLabel(facilityCard_);
    titleCol->addLayout(titleRow);
    titleCol->addWidget(facMetaLabel_);

    auto* closeBtn = new QPushButton(QStringLiteral("×"), facilityCard_);
    closeBtn->setObjectName(QStringLiteral("FacCloseBtn"));
    closeBtn->setFixedSize(24, 24);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setToolTip(QStringLiteral("关闭详情 (Esc)"));
    connect(closeBtn, &QPushButton::clicked, this, &MapView::hideFacilityDetail);

    header->addWidget(facIconBadge_, 0, Qt::AlignTop);
    header->addLayout(titleCol, 1);
    header->addWidget(closeBtn, 0, Qt::AlignTop);
    root->addLayout(header);

    facHoursLabel_ = new QLabel(facilityCard_);
    facHoursLabel_->setWordWrap(true);
    root->addWidget(facHoursLabel_);

    facDescLabel_ = new QLabel(facilityCard_);
    facDescLabel_->setWordWrap(true);
    root->addWidget(facDescLabel_);

    facCoordLabel_ = new QLabel(facilityCard_);
    facCoordLabel_->setWordWrap(true);
    root->addWidget(facCoordLabel_);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);

    auto* startBtn = new QPushButton(QStringLiteral("设为起点"), facilityCard_);
    startBtn->setObjectName(QStringLiteral("FacStartBtn"));
    startBtn->setCursor(Qt::PointingHandCursor);
    startBtn->setFixedHeight(28);
    connect(startBtn, &QPushButton::clicked, this, [this]() {
        if (selectedFacilityNode_ >= 0) {
            emit facilitySetAsStart(selectedFacilityNode_);
        }
    });

    auto* endBtn = new QPushButton(QStringLiteral("设为终点"), facilityCard_);
    endBtn->setObjectName(QStringLiteral("FacEndBtn"));
    endBtn->setCursor(Qt::PointingHandCursor);
    endBtn->setFixedHeight(28);
    connect(endBtn, &QPushButton::clicked, this, [this]() {
        if (selectedFacilityNode_ >= 0) {
            emit facilitySetAsEnd(selectedFacilityNode_);
        }
    });

    auto* viaBtn = new QPushButton(QStringLiteral("+ 途经点"), facilityCard_);
    viaBtn->setObjectName(QStringLiteral("FacViaBtn"));
    viaBtn->setCursor(Qt::PointingHandCursor);
    viaBtn->setFixedHeight(28);
    connect(viaBtn, &QPushButton::clicked, this, [this]() {
        if (selectedFacilityNode_ >= 0) {
            emit facilityAddWaypoint(selectedFacilityNode_);
        }
    });

    btnRow->addWidget(startBtn, 1);
    btnRow->addWidget(endBtn, 1);
    btnRow->addWidget(viaBtn, 1);
    root->addLayout(btnRow);

    updateFacilityCardTheme();
}

void MapView::updateFacilityCardTheme() {
    if (facilityCard_ == nullptr) return;
    const bool dark = MapStyle::darkSkin;
    const QString bg = dark ? QStringLiteral("rgba(22, 31, 48, 244)") : QStringLiteral("rgba(255, 255, 255, 246)");
    const QString border = dark ? QStringLiteral("#334155") : QStringLiteral("#cbd5e1");
    const QString titleFg = dark ? QStringLiteral("#f1f5f9") : QStringLiteral("#0f172a");
    const QString subFg = dark ? QStringLiteral("#94a3b8") : QStringLiteral("#475569");
    const QString mutedFg = dark ? QStringLiteral("#64748b") : QStringLiteral("#64748b");
    const QString btnBg = dark ? QStringLiteral("#1e293b") : QStringLiteral("#f1f5f9");
    const QString btnHover = dark ? QStringLiteral("#334155") : QStringLiteral("#e2e8f0");
    const QString btnFg = dark ? QStringLiteral("#e2e8f0") : QStringLiteral("#1e293b");

    facilityCard_->setStyleSheet(QStringLiteral(
        "QFrame#FacilityDetailCard {"
        "  background:%1; border:1px solid %2; border-radius:12px;"
        "}"
        "QPushButton#FacCloseBtn {"
        "  background:transparent; color:%4; border:none; border-radius:12px; font-size:15px; font-weight:700;"
        "}"
        "QPushButton#FacCloseBtn:hover { background:%6; color:%3; }"
        "QPushButton#FacStartBtn {"
        "  background:#16a34a; color:#ffffff; border:none; border-radius:6px; font-size:11.5px; font-weight:600;"
        "}"
        "QPushButton#FacStartBtn:hover { background:#15803d; }"
        "QPushButton#FacEndBtn {"
        "  background:#2563eb; color:#ffffff; border:none; border-radius:6px; font-size:11.5px; font-weight:600;"
        "}"
        "QPushButton#FacEndBtn:hover { background:#1d4ed8; }"
        "QPushButton#FacViaBtn {"
        "  background:%6; color:%8; border:1px solid %2; border-radius:6px; font-size:11.5px; font-weight:600;"
        "}"
        "QPushButton#FacViaBtn:hover { background:%7; }")
                                     .arg(bg, border, titleFg, subFg, mutedFg, btnBg, btnHover, btnFg));

    facTitleLabel_->setStyleSheet(
        QStringLiteral("font-size:14px; font-weight:700; color:%1;").arg(titleFg));
    facMetaLabel_->setStyleSheet(
        QStringLiteral("font-size:11.5px; color:%1;").arg(subFg));
    facHoursLabel_->setStyleSheet(
        QStringLiteral("font-size:11.5px; color:%1;").arg(titleFg));
    facDescLabel_->setStyleSheet(
        QStringLiteral("font-size:11.5px; color:%1;").arg(subFg));
    facCoordLabel_->setStyleSheet(
        QStringLiteral("font-size:11px; color:%1;").arg(mutedFg));
}

void MapView::repositionFacilityCard() {
    if (facilityCard_ == nullptr || !facilityCard_->isVisible()) return;
    facilityCard_->adjustSize();
    const int margin = 14;
    const int x = margin;
    const int y = std::max(margin, height() - facilityCard_->height() - margin);
    facilityCard_->move(x, y);
    facilityCard_->raise();
}

void MapView::showFacilityDetail(int nodeId) {
    if (service_ == nullptr || facilityCard_ == nullptr) return;
    const ts::DirectedGraph& g = service_->graph();
    if (nodeId < 0 || nodeId >= g.nodeCount()) return;
    const auto& node = g.node(nodeId);
    if (node.kind != ts::NodeKind::Facility) return;

    selectedFacilityNode_ = nodeId;
    for (QGraphicsItem* it : facilityItems_) {
        if (auto* fm = dynamic_cast<FacilityMarkerItem*>(it)) {
            fm->setSelectedMarker(fm->nodeId() == nodeId);
        }
    }

    QString rawCategory;
    double rating = 4.4;
    double heat = 320.0;
    const auto& pois = service_->pois();
    for (int i = 0; i < pois.size(); ++i) {
        if (pois[i].nodeId == nodeId) {
            rawCategory = QString::fromStdString(pois[i].category);
            rating = pois[i].rating;
            heat = pois[i].heat;
            break;
        }
    }

    const QString name = QString::fromStdString(node.name);
    const FacilityVisualMeta meta = classifyFacility(name, rawCategory);

    facIconBadge_->setText(meta.badgeGlyph);
    facIconBadge_->setStyleSheet(QStringLiteral(
        "background:%1; color:#ffffff; border-radius:17px; font-size:13px; font-weight:800;")
                                     .arg(meta.color.name()));
    facTitleLabel_->setText(name);
    facCategoryBadge_->setText(meta.categoryLabel);
    facCategoryBadge_->setStyleSheet(QStringLiteral(
        "background:rgba(%1,%2,%3,28); color:%4; border:1px solid rgba(%1,%2,%3,90);"
        "border-radius:9px; padding:1px 7px; font-size:11px; font-weight:600;")
                                         .arg(meta.color.red())
                                         .arg(meta.color.green())
                                         .arg(meta.color.blue())
                                         .arg(meta.color.name()));

    const QPointF p = mapPoint(node.x, node.y);
    const double distM = hasFocusPos_
                             ? std::hypot(p.x() - focusScenePos_.x(), p.y() - focusScenePos_.y())
                             : 0.0;
    const QString distText = distM >= 1000.0
                                 ? QStringLiteral("距中心 %1 km").arg(distM / 1000.0, 0, 'f', 2)
                                 : QStringLiteral("距中心约 %1 m").arg(static_cast<int>(std::lround(distM)));

    facMetaLabel_->setText(QStringLiteral("★ %1 分  ·  热度 %2  ·  %3")
                               .arg(rating, 0, 'f', 1)
                               .arg(static_cast<int>(std::lround(heat)))
                               .arg(distText));
    facHoursLabel_->setText(meta.openHours);
    facDescLabel_->setText(meta.serviceHint);

    const QString siteName = customGeoActive_
                                 ? customGeoName_
                                 : QString::fromStdString(service_->site().name);
    facCoordLabel_->setText(QStringLiteral("所属区域：%1  ·  图节点 #%2 (%3, %4)")
                                .arg(siteName)
                                .arg(nodeId)
                                .arg(node.x, 0, 'f', 0)
                                .arg(node.y, 0, 'f', 0));

    facilityCard_->show();
    repositionFacilityCard();
}

void MapView::hideFacilityDetail() {
    selectedFacilityNode_ = ts::kInvalidNode;
    for (QGraphicsItem* it : facilityItems_) {
        if (auto* fm = dynamic_cast<FacilityMarkerItem*>(it)) {
            fm->setSelectedMarker(false);
        }
    }
    if (facilityCard_ != nullptr) {
        facilityCard_->hide();
    }
}

void MapView::clearFacilityItems() {
    for (QGraphicsItem* it : facilityItems_) {
        if (scene_ != nullptr) scene_->removeItem(it);
        delete it;
    }
    facilityItems_.clear();
}

void MapView::drawFacilityMarkers() {
    clearFacilityItems();
    if (service_ == nullptr || scene_ == nullptr || !roadGraphReady()) return;
    // 基础设施矢量图标仅在高德平面图（Amap2D）中呈现，与纯路网/卫星图清晰区分
    if (layerMode_ != MapLayerMode::Amap2D) return;

    const ts::DirectedGraph& g = service_->graph();
    const auto& pois = service_->pois();
    QHash<int, QString> catByNode;
    catByNode.reserve(pois.size());
    for (int i = 0; i < pois.size(); ++i) {
        catByNode.insert(pois[i].nodeId, QString::fromStdString(pois[i].category));
    }

    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        if (n.kind != ts::NodeKind::Facility) continue;
        const QString name = QString::fromStdString(n.name);
        const FacilityVisualMeta meta = classifyFacility(name, catByNode.value(i));
        auto* marker = new FacilityMarkerItem(i, name, meta);
        marker->setPos(mapPoint(n.x, n.y));
        if (i == selectedFacilityNode_) {
            marker->setSelectedMarker(true);
        }
        scene_->addItem(marker);
        facilityItems_.append(marker);
    }
}

void MapView::applyTheme() {
    updateFacilityCardTheme();
    if (layerMode_ == MapLayerMode::Schematic) {
        setBackgroundBrush(mapSkin(QColor(242, 245, 240)));
    }
    // rebuild() 会清空场景并按当前 MapStyle 重建矢量图层与路网叠加
    rebuild();
}

void MapView::setService(const ts::RouteService* service) {
    service_ = service;
    customGeoActive_ = false;
    extractedKey_ = -1;
    extractedLanduseKey_ = -1;
    fallbackGraphAccepted_ = false;
    tileSource_.clearRealLanduse();
    rebuild();
}

void MapView::setCustomGeoTarget(const QString& name,
                                 double lat,
                                 double lon,
                                 bool isCampus,
                                 bool isWgs84) {
    customGeoActive_ = true;
    customGeoIsCampus_ = isCampus;
    customGeoName_ = name;
    if (isWgs84) {
        wgs84ToGcj02(lat, lon, customGcjLat_, customGcjLon_);
    } else {
        customGcjLat_ = lat;
        customGcjLon_ = lon;
    }
    customGeoZoom_ = isCampus ? 17 : 16;
    ++customExtractCounter_;
    extractedKey_ = -1;
    extractedLanduseKey_ = -1;
    fallbackGraphAccepted_ = false;
    tileSource_.clearRealLanduse();
    rebuild();
}

void MapView::clearCustomGeoTarget() {
    if (!customGeoActive_) return;
    customGeoActive_ = false;
    customGeoIsCampus_ = false;
    customGeoName_.clear();
    extractedKey_ = -1;
    extractedLanduseKey_ = -1;
    fallbackGraphAccepted_ = false;
    tileSource_.clearRealLanduse();
    rebuild();
}

bool MapView::isCampusTarget() const {
    if (customGeoActive_) return customGeoIsCampus_;
    return service_ != nullptr && service_->site().kind == ts::SiteKind::Campus;
}

bool MapView::roadGraphReady() const {
    if (service_ == nullptr) return false;
    if (fallbackGraphAccepted_) return true;
    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
    return extractedKey_ == curKey;
}

QRectF MapView::panSceneRect(const QRectF& bounds) const {
    if (bounds.isEmpty()) return bounds;
    // 卫星图可按需动态加载周边瓦片，留 4 倍缓冲；矢量底图留 1.5 倍缓冲，
    // 确保放大后拖动任意边缘景点都不会撞上不合理的硬边界。
    const double mult = (layerMode_ == MapLayerMode::AmapSatellite) ? 4.0 : 1.5;
    const double padX = std::max(bounds.width(), 200.0) * mult;
    const double padY = std::max(bounds.height(), 200.0) * mult;
    return bounds.adjusted(-padX, -padY, padX, padY);
}

void MapView::setLayerMode(MapLayerMode mode) {
    if (layerMode_ == mode) return;
    layerMode_ = mode;
    rebuild();
}

void MapView::setRoadOverlayVisible(bool visible) {
    if (showRoadOverlay_ == visible) return;
    showRoadOverlay_ = visible;
    if (vectorLayer_ != nullptr && roadGraphReady()) {
        vectorLayer_->setRoadVisible(visible);
    }
    for (QGraphicsItem* it : roadItems_) it->setVisible(visible);
    for (QGraphicsItem* it : roadCasingItems_) it->setVisible(visible);
}

void MapView::clearGraphItems() {
    auto removeList = [this](QList<QGraphicsItem*>& list) {
        for (QGraphicsItem* it : list) {
            scene_->removeItem(it);
            delete it;
        }
        list.clear();
    };
    removeList(roadItems_);
    removeList(roadCasingItems_);
    removeList(nodeItems_);
    removeList(focusItems_);
    removeList(selectionItems_);
    removeList(pathItems_);
}

bool MapView::currentSiteGeo(double& gcjLat, double& gcjLon, int& baseZoom) const {
    if (customGeoActive_) {
        gcjLat = customGcjLat_;
        gcjLon = customGcjLon_;
        baseZoom = customGeoZoom_;
        return true;
    }
    if (service_ == nullptr) return false;
    const travel::ui::SiteGeo raw = siteGeoFor(service_->site());
    wgs84ToGcj02(raw.lat, raw.lon, gcjLat, gcjLon);
    baseZoom = raw.zoom;
    return true;
}

void MapView::onGraphReplaced() {
    if (service_ == nullptr) return;
    ++graphRevision_;
    if (layerMode_ == MapLayerMode::Amap2D || layerMode_ == MapLayerMode::Schematic) {
        const QRectF newWorld = sceneWorldRect();
        if (!newWorld.isEmpty()) {
            const bool boundsChanged = (newWorld != mapBounds_);
            mapBounds_ = newWorld;
            double gcjLat = 0.0, gcjLon = 0.0;
            int zoom = 16;
            if (currentSiteGeo(gcjLat, gcjLon, zoom)) {
                double fx = 0.0, fy = 0.0;
                latLonToFracTileXY(gcjLat, gcjLon, zoom, fx, fy);
                const int sx = static_cast<int>(std::floor(fx - kGridX * 0.5 + 0.5));
                const int sy = static_cast<int>(std::floor(fy - kGridY * 0.5 + 0.5));
                const double mpp = travel::ui::metersPerPixel(gcjLat, zoom);
                const QPointF geoPos((fx - sx) * 256.0 * mpp, (fy - sy) * 256.0 * mpp);
                focusScenePos_ = newWorld.contains(geoPos) ? geoPos : newWorld.center();
                hasFocusPos_ = true;
            } else {
                focusScenePos_ = newWorld.center();
                hasFocusPos_ = true;
            }
            scene_->setSceneRect(panSceneRect(mapBounds_));
            if (layerMode_ == MapLayerMode::Schematic) {
                drawBackdrop();
                const QString targetTag = customGeoActive_
                                              ? customGeoName_
                                              : QString::fromStdString(service_->site().name);
                emit tileStatusChanged(
                    QStringLiteral("「%1」纯矢量路网 · 真实街道骨架").arg(targetTag));
            }
            if (vectorLayer_ != nullptr) {
                lastSyncedNodes_ = service_->graph().nodeCount();
                lastSyncedEdges_ = service_->graph().edgeCount();
                tileSource_.setGraph(&service_->graph(), newWorld, currentGraphKey());
                vectorLayer_->setWorldRect(newWorld);
                vectorLayer_->setRoadVisible(showRoadOverlay_);
                vectorLayer_->setLabelsVisible(true);
                vectorLayer_->invalidateTiles();
            }
            if (boundsChanged && !userZoomed_) {
                fitAll();
            }
        }
    }
    hideFacilityDetail();
    drawFacilityMarkers();
    redrawGraphOverlay();
    refreshPoiLabelTiles(true);
}

void MapView::acceptFallbackGraph() {
    fallbackGraphAccepted_ = true;
    onGraphReplaced();
}

void MapView::redrawGraphOverlay() {
    if (service_ == nullptr) return;
    if (vectorLayer_ != nullptr) {
        refreshVectorTiles();
    }
    clearGraphItems();
    // 真实路网仍在异步提取中时，绝不把 Dataset::buildSite 的固定示意网格提前画出来
    if (!roadGraphReady()) {
        drawFocusLandmark();
        return;
    }
    drawRoads();
    drawNodes();
    drawFocusLandmark();
    drawSelection();
    // clearGraphItems() 会连路径缎带一起删掉，这里必须补画，否则缩放一次路线就没了。
    redrawCachedRoute();
}

void MapView::rebuild() {
    ++tileGen_;
    ++poiLabelGen_;
    pendingTiles_ = 0;
    loadedTiles_ = 0;
    scene_->clear();
    // scene_->clear() 会 delete 所有 item，矢量图层与底板指针必须同步置空，
    // 否则后续 refreshVectorTiles()/drawBackdrop() 会访问已销毁对象。
    vectorLayer_ = nullptr;
    backdropItem_ = nullptr;
    activeTileZoom_ = -1;
    activePoiLabelZoom_ = -1;
    poiLabelWorld_ = QRectF();
    poiBaseReady_ = false;
    tileItems_.clear();
    poiLabelClipItem_ = nullptr;
    poiLabelTileItems_.clear();
    nodeItems_.clear();
    facilityItems_.clear();
    hideFacilityDetail();
    focusItems_.clear();
    selectionItems_.clear();
    pathItems_.clear();
    roadItems_.clear();
    roadCasingItems_.clear();
    if (service_ == nullptr) return;

    double gcjLat = 0.0;
    double gcjLon = 0.0;
    int zoom = 16;
    if (!currentSiteGeo(gcjLat, gcjLon, zoom)) return;

    metersPerPx_ = travel::ui::metersPerPixel(gcjLat, zoom);

    const double worldW = kGridX * 256.0 * metersPerPx_;
    const double worldH = kGridY * 256.0 * metersPerPx_;
    mapBounds_ = QRectF(0.0, 0.0, worldW, worldH);

    // 精确亚瓦片定位：计算目标景点的准确像素坐标，确保景区/地标始终落在视野正中央！
    double fracX = 0.0, fracY = 0.0;
    latLonToFracTileXY(gcjLat, gcjLon, zoom, fracX, fracY);
    const int startX = static_cast<int>(std::floor(fracX - kGridX * 0.5 + 0.5));
    const int startY = static_cast<int>(std::floor(fracY - kGridY * 0.5 + 0.5));
    poiBaseZoom_ = zoom;
    poiBaseStartX_ = startX;
    poiBaseStartY_ = startY;
    poiBaseCellW_ = 256.0 * metersPerPx_;
    poiBaseReady_ = true;
    const QPointF geoFocusPos((fracX - startX) * 256.0 * metersPerPx_,
                              (fracY - startY) * 256.0 * metersPerPx_);
    focusScenePos_ = geoFocusPos;
    hasFocusPos_ = true;

    if (layerMode_ == MapLayerMode::Schematic) {
        // 纯路网模式同样提取真实高德街道骨架（而非停留在示意网格或上一个站点的校园路网），
        // 确保切换任意景点后纯路网与实景卫星/平面图保持一致。
        if (roadGraphReady()) {
            const QRectF world = sceneWorldRect();
            if (!world.isEmpty()) {
                mapBounds_ = world;
                focusScenePos_ = world.contains(geoFocusPos) ? geoFocusPos : world.center();
            }
        }
        setBackgroundBrush(mapSkin(QColor(242, 245, 240)));
        drawBackdrop();
        scene_->setSceneRect(panSceneRect(mapBounds_));
        userZoomed_ = false;
        fitAll();
        loadRoadSkeletonOnly();
        const QString targetTag = customGeoActive_
                                      ? customGeoName_
                                      : QString::fromStdString(service_->site().name);
        if (roadGraphReady()) {
            const QRectF newWorld = sceneWorldRect();
            if (!newWorld.isEmpty() && newWorld != mapBounds_) {
                mapBounds_ = newWorld;
                focusScenePos_ = newWorld.contains(geoFocusPos) ? geoFocusPos : newWorld.center();
                drawBackdrop();
                scene_->setSceneRect(panSceneRect(newWorld));
                fitAll();
            }
            emit tileStatusChanged(
                QStringLiteral("「%1」纯矢量路网 · 真实街道骨架").arg(targetTag));
        } else {
            emit tileStatusChanged(QStringLiteral("正在提取「%1」真实路网...").arg(targetTag));
        }
    } else {
        setBackgroundBrush(layerMode_ == MapLayerMode::AmapSatellite ? QColor(20, 28, 36)
                                                                     : mapSkin(QColor(244, 242, 237)));
        if (layerMode_ == MapLayerMode::Amap2D) {
            // 仅当真实路网已就绪时才用路网包围盒；否则保持真实瓦片世界范围 (0,0,worldW,worldH)，
            // 避免切换站点时闪出 Dataset::buildSite 的固定假网格路网与错位视野。
            const bool ready = roadGraphReady();
            if (ready) {
                const QRectF world = sceneWorldRect();
                if (!world.isEmpty()) {
                    mapBounds_ = world;
                    focusScenePos_ = world.contains(geoFocusPos) ? geoFocusPos : world.center();
                }
            }
            hasFocusPos_ = true;
            // 平面图改为矢量底图：不再下载 256px 栅格瓦片，几何以矢量存储、
            // 由 QPainterPath 在设备坐标系现画，放大到任意倍数都重新栅格化。
            vectorLayer_ = new LocalTileLayer();
            vectorLayer_->setTileSource(&tileSource_);
            vectorLayer_->setFacilityLabelsVisible(showFacilityLabels_);
            vectorLayer_->setRoadVisible(ready && showRoadOverlay_);
            vectorLayer_->setLabelsVisible(ready);
            vectorLayer_->setRoadColorFn([this](const travel::ui::TileFeature& f) {
                // eid 是路网中的边序号，用它查当前时刻的拥堵度再着色；
                // 没有 eid（例如建筑/注记层误入）时退回中性色。
                const int eid = f.props.value(QStringLiteral("eid"), -1).toInt();
                if (eid >= 0 && service_ != nullptr) {
                    return roadColor(service_->graph().congestion(eid, clock_));
                }
                return QColor(120, 132, 146);
            });
            lastSyncedNodes_ = service_->graph().nodeCount();
            lastSyncedEdges_ = service_->graph().edgeCount();
            tileSource_.setGraph(&service_->graph(), mapBounds_, currentGraphKey());
            vectorLayer_->setWorldRect(mapBounds_);
            vectorLayer_->setStyle(MapStyle::forZoom(currentTileZoom()));
            activeTileZoom_ = -1;
            scene_->addItem(vectorLayer_);
            scene_->setSceneRect(panSceneRect(mapBounds_));
            userZoomed_ = false;
            fitAll();
            // 底图已矢量化，但「从高德纯路网图层提取真实街道骨架」的链路仍然保留：
            // 它只下载隐藏的路网图层用于提取，不产生可见像素瓦片。
            loadRoadSkeletonOnly();
            // 同步/异步拉取同网格真实高德 2D 平面图瓦片，提取真实湖泊、绿地、广场与建筑轮廓
            loadRealLanduseOnly();
            // 若缓存命中同步完成了提取，需要立即同步新路网包围盒并重新适配视野。
            if (vectorLayer_ != nullptr && service_ != nullptr && roadGraphReady()) {
                vectorLayer_->setRoadVisible(showRoadOverlay_);
                vectorLayer_->setLabelsVisible(true);
                const QRectF newWorld = sceneWorldRect();
                if (!newWorld.isEmpty() && newWorld != mapBounds_) {
                    mapBounds_ = newWorld;
                    focusScenePos_ = newWorld.contains(geoFocusPos) ? geoFocusPos : newWorld.center();
                    tileSource_.setGraph(&service_->graph(), newWorld, currentGraphKey());
                    vectorLayer_->setWorldRect(newWorld);
                    scene_->setSceneRect(panSceneRect(newWorld));
                    fitAll();
                }
            }
        } else {
            // 必须先 setSceneRect + fitAll() 再铺卫星瓦片，否则 loadRealMapTiles()
            // 会读取切换前的旧 viewScale 与旧视口矩形，导致初始层级与提取区域错乱。
            scene_->setSceneRect(panSceneRect(mapBounds_));
            userZoomed_ = false;
            fitAll();
            loadRealMapTiles();
        }
    }

    clearGraphItems();
    if (roadGraphReady()) {
        drawRoads();
        drawNodes();
        drawFacilityMarkers();
        drawFocusLandmark();
        drawSelection();
    } else {
        drawFocusLandmark();
    }
    // 场景尺寸与视图变换都已确定，此时才能正确推导瓦片层级并加载可见瓦片。
    refreshVectorTiles();
    refreshPoiLabelTiles(true);
    // scene_->clear() 删掉了包括路线在内的所有图元，切站点/换图层后要补画。
    redrawCachedRoute();
}

void MapView::drawBackdrop() {
    if (backdropItem_ != nullptr) {
        scene_->removeItem(backdropItem_);
        delete backdropItem_;
        backdropItem_ = nullptr;
    }
    QPainterPath basePatch;
    basePatch.addRoundedRect(mapBounds_, 12, 12);
    auto* baseItem = scene_->addPath(basePatch, QPen(mapSkin(QColor(214, 224, 214)), 1.5),
                                     QBrush(mapSkin(QColor(246, 248, 244))));
    baseItem->setZValue(-10);
    backdropItem_ = baseItem;
}

void MapView::loadRealMapTiles() {
    double gcjLat = 0.0;
    double gcjLon = 0.0;
    int zoom = 16;
    if (!currentSiteGeo(gcjLat, gcjLon, zoom)) return;

    // 记录基准层级信息，供影像金字塔换级时复用。
    {
        double fx = 0.0, fy = 0.0;
        latLonToFracTileXY(gcjLat, gcjLon, zoom, fx, fy);
        rasterBaseZoom_ = zoom;
        rasterBaseFracX_ = fx;
        rasterBaseFracY_ = fy;
        rasterBaseCellW_ = 256.0 * metersPerPx_;
    }
    // 锚点就是站点在场景里的位置（与矢量路网同一坐标系）。
    // 固定成中心点而不是「首帧反推」，才能保证任意层级下影像都
    // 与路网对齐；不然重建（如真实路网提取完成后）会重新锚到错位置。
    // 地理锚点就是「站点地理坐标」在场景里落在哪里——
    // 即 focusScenePos_（景区图钉）。用路网包围盒中心会使影像与景区错位，
    // 因为合成路网与真实地理点并不重合。
    if (hasFocusPos_) {
        rasterAnchorScene_ = focusScenePos_;
        rasterAnchorSet_ = true;
    } else if (mapBounds_.isValid() && mapBounds_.width() > 1.0) {
        rasterAnchorScene_ = mapBounds_.center();
        rasterAnchorSet_ = true;
    } else {
        rasterAnchorSet_ = false;
    }
    // 首次布局也要按当前视图比例选层级：重建往往发生在用户已经放大之后，
    // 若还按基准层级铺布，会把一张低层瓦片拉成巨大的模糊块。
    int want = rasterBaseZoom_;
    const double vs = viewScale();
    if (vs > 0.0) {
        const double rawLevel =
            std::log2(std::max(1e-9, 156543.03392 * std::cos(gcjLat * kPi / 180.0) * vs));
        want = static_cast<int>(std::lround(rawLevel));
        want = clampRasterZoom(want, rasterBaseZoom_);
    }
    activeRasterZoom_ = want;
    layoutRasterGrid(want, true);
}

// 按给定层级铺一层影像瓦片网格。换级时只换 zoom，场景位置保持不变。
void MapView::layoutRasterGrid(int zoom, bool feedExtractorOnly) {
    Q_UNUSED(feedExtractorOnly);
    double gcjLat = 0.0, gcjLon = 0.0;
    int baseZoom = 16;
    if (!currentSiteGeo(gcjLat, gcjLon, baseZoom)) return;
    double fracX = 0.0, fracY = 0.0;
    latLonToFracTileXY(gcjLat, gcjLon, zoom, fracX, fracY);
    // 每个层级每像素米数不同，必须统一用 GCJ-02 纬度计算，
    // 否则换级后影像尺度与基准层/路网坐标系产生微小漂移。
    const double mpp = travel::ui::metersPerPixel(gcjLat, zoom);
    const double cellW = 256.0 * mpp;
    const double cellH = 256.0 * mpp;

    // 网格必须盖住「当前可见区域」，而不是围绕站点画一个固定 4x3。
    // 用户放大后视口只对应几张瓦片，固定网格会把大片区域留白。
    // 这里把可视矩形的四角换算成瓦片坐标后取包围范围。
    const double tileSceneSize = 256.0 * mpp;
    double fLeft = fracX;
    double fTop = fracY;
    double fRight = fracX;
    double fBottom = fracY;
    if (rasterAnchorSet_ && tileSceneSize > 1e-9) {
        const QRectF vis = mapToScene(viewport()->rect()).boundingRect();
        const double baseFx = fracX + (vis.left() - rasterAnchorScene_.x()) / tileSceneSize;
        const double baseFy = fracY + (vis.top() - rasterAnchorScene_.y()) / tileSceneSize;
        const double rightFx = fracX + (vis.right() - rasterAnchorScene_.x()) / tileSceneSize;
        const double bottomFy = fracY + (vis.bottom() - rasterAnchorScene_.y()) / tileSceneSize;
        fLeft = std::min(baseFx, rightFx);
        fRight = std::max(baseFx, rightFx);
        fTop = std::min(baseFy, bottomFy);
        fBottom = std::max(baseFy, bottomFy);
    } else {
        fLeft = fracX - kGridX * 0.5;
        fRight = fracX + kGridX * 0.5;
        fTop = fracY - kGridY * 0.5;
        fBottom = fracY + kGridY * 0.5;
    }
    int startX = static_cast<int>(std::floor(fLeft)) - 1;
    int startY = static_cast<int>(std::floor(fTop)) - 1;
    int spanX = static_cast<int>(std::ceil(fRight)) + 1 - startX;
    int spanY = static_cast<int>(std::ceil(fBottom)) + 1 - startY;
    // 单次请求量上限：最多 10x8 张，超出就从中心往外裁。
    const int maxSpanX = 10;
    const int maxSpanY = 8;
    if (spanX > maxSpanX) {
        const int centre = static_cast<int>(std::floor(fracX));
        startX = centre - maxSpanX / 2;
        spanX = maxSpanX;
    }
    if (spanY > maxSpanY) {
        const int centre = static_cast<int>(std::floor(fracY));
        startY = centre - maxSpanY / 2;
        spanY = maxSpanY;
    }
    spanX = std::max(1, spanX);
    spanY = std::max(1, spanY);

    // 网格原点必须落在「让站点中心保持在固定场景坐标」的位置上。
    // 只按 (0,0) 起铺的话，换到更高层级后站点在地理上偏移了半个瓦片条，
    // 影像就会和矢量路网/节点整体错开——这正是换级后对不上的原因。
    const double localX = (fracX - startX) * cellW;
    const double localY = (fracY - startY) * cellH;
    if (!rasterAnchorSet_) {
        rasterAnchorScene_ = QPointF(localX, localY);
        rasterAnchorSet_ = true;
    }
    const QPointF gridOrigin(rasterAnchorScene_.x() - localX,
                             rasterAnchorScene_.y() - localY);
    rasterTileWorld_ = QRectF(gridOrigin, QSizeF(spanX * cellW, spanY * cellH));

    const int gen = tileGen_;
    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
    const bool needExtract = (extractedKey_ != curKey);

    if (needExtract) {
        // 记录拼图网格原点与每像素米数：提取器输出的节点坐标以拼图左上角为原点，
        // 只有加上 gridOrigin 才能与下面按 cellPos 摆放的瓦片严丝合缝。
        stitchedRoadOrigin_ = gridOrigin;
        stitchedRoadMpp_ = mpp;
        stitchedRoadImage_ = QImage(spanX * 256, spanY * 256, QImage::Format_ARGB32);
        stitchedRoadImage_.fill(Qt::transparent);
        stitchedRoadDone_ = 0;
        stitchedRoadTotal_ = spanX * spanY;
    }

    QDir().mkpath(QStringLiteral("cache/tiles"));

    const bool isSat = (layerMode_ == MapLayerMode::AmapSatellite);
    pendingTiles_ = isSat ? (spanX * spanY * 2) : (spanX * spanY);
    if (needExtract) {
        pendingTiles_ += spanX * spanY;
    }
    loadedTiles_ = 0;
    const QString targetTag = customGeoActive_ ? customGeoName_ : QString::fromStdString(service_->site().name);
    emit tileStatusChanged(isSat ? QStringLiteral("正在定位「%1」高德卫星图与真实路网...").arg(targetTag)
                                 : QStringLiteral("正在定位「%1」高德平面图与真实路网...").arg(targetTag));

    for (int gy = 0; gy < spanY; ++gy) {
        for (int gx = 0; gx < spanX; ++gx) {
            const int tx = startX + gx;
            const int ty = startY + gy;
            const QPointF cellPos = gridOrigin + QPointF(gx * cellW, gy * cellH);
            const int serverIdx = ((tx + ty) & 3) + 1;

            if (!isSat) {
                auto* item = new QGraphicsPixmapItem();
                item->setPos(cellPos);
                item->setScale(mpp);
                item->setZValue(-10);
                scene_->addItem(item);
                tileItems_.append(item);

                const QString url2d = QStringLiteral(
                                          "https://webrd0%1.is.autonavi.com/appmaptile?"
                                          "lang=zh_cn&size=1&scale=1&style=8&x=%2&y=%3&z=%4")
                                          .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amap2d"), url2d, tx, ty, zoom, gx, gy,
                                false, item, gen);
            } else {
                auto* satItem = new QGraphicsPixmapItem();
                satItem->setPos(cellPos);
                satItem->setScale(mpp);
                satItem->setZValue(-10);
                scene_->addItem(satItem);
                tileItems_.append(satItem);

                const QString satUrl = QStringLiteral(
                                           "https://webst0%1.is.autonavi.com/appmaptile?"
                                           "style=6&x=%2&y=%3&z=%4")
                                           .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amapsat"), satUrl, tx, ty, zoom, gx, gy,
                                false, satItem, gen);

                // 注：高德的注记层（style=8）在 z17 以上基本为空，
                // 而它在低层级里是「整张地图」的渲染结果，被放大后会变成
                // 巨大的模糊字块。因此只在基准层级使用它，深层级改用
                // 我们自己的矢量注记（起点/终点/景区名）。
                if (zoom <= rasterBaseZoom_) {
                    auto* lblItem = new QGraphicsPixmapItem();
                    lblItem->setPos(cellPos);
                    lblItem->setScale(mpp);
                    lblItem->setZValue(-9);
                    scene_->addItem(lblItem);
                    tileItems_.append(lblItem);

                    const QString lblUrl = QStringLiteral(
                                               "https://webst0%1.is.autonavi.com/appmaptile?"
                                               "style=8&x=%2&y=%3&z=%4")
                                               .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                    fetchSingleTile(QStringLiteral("amaplbl"), lblUrl, tx, ty, zoom, gx, gy,
                                    false, lblItem, gen);
                } else {
                    --pendingTiles_;
                }
            }

            if (needExtract) {
                const QString roadUrl = QStringLiteral(
                                            "https://webst0%1.is.autonavi.com/appmaptile?"
                                            "style=8&ltype=2&x=%2&y=%3&z=%4")
                                            .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
                fetchSingleTile(QStringLiteral("amaproad"), roadUrl, tx, ty, zoom, gx, gy,
                                true, nullptr, gen);
            }
        }
    }
}

void MapView::fetchSatelliteAncestor(int zoom, int tx, int ty, int gx, int gy,
                                     QGraphicsPixmapItem* targetItem, int gen, int depth)
{
    Q_UNUSED(gx);
    Q_UNUSED(gy);
    if (targetItem == nullptr || gen != tileGen_) return;

    // 从立即父层开始逐层往上找。已缓存的层直接判定，
    // 避免为了一张占位图反复请求同一个 URL。
    const int kMaxDepth = 6;
    for (int d = std::max(1, depth); d <= kMaxDepth; ++d) {
        const int pz = zoom - d;
        if (pz < 10) break;
        const int ptx = tx >> d;
        const int pty = ty >> d;
        const int subX = tx - (ptx << d);
        const int subY = ty - (pty << d);
        const int n = 1 << d;

        // 路径统一由 tileCachePath 生成，别再手拼格式——两处拼法一旦不一致，
        // 就会出现「刚下载的瓦片下次还是找不着」的假缓存未命中。
        const QString cacheFile = tileCachePath(QStringLiteral("amapsat"), pz, ptx, pty);
        if (!QFile::exists(cacheFile)) continue;

        QImage cached(cacheFile);
        if (cached.isNull() || isPlaceholderTile(cached)) continue;

        // 在父瓦片里裁出当前瓦片对应的那一块，再放大到 256px。
        const int cell = std::max(1, cached.width() / n);
        QImage crop = cached.copy(QRect(subX * cell, subY * cell, cell, cell));
        if (crop.isNull()) continue;
        if (crop.width() != 256 || crop.height() != 256) {
            crop = crop.scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        targetItem->setPixmap(QPixmap::fromImage(crop));
        targetItem->setVisible(true);
        ++loadedTiles_;
        return;
    }

    // 缓存里也没有可用的父层：网络请求紧邻的父瓦片，
    // 若它也是占位图就再往上一层。
    if (depth > kMaxDepth) {
        targetItem->setVisible(false);
        ++loadedTiles_;
        return;
    }
    const int pz = zoom - depth;
    if (pz < 10) {
        targetItem->setVisible(false);
        ++loadedTiles_;
        return;
    }
    const int ptx = tx >> depth;
    const int pty = ty >> depth;
    const QString cacheFile = tileCachePath(QStringLiteral("amapsat"), pz, ptx, pty);
    const int serverIdx = ((ptx + pty) & 3) + 1;
    const QString directUrl = travel::ui::amapSatelliteTileUrl(ptx, pty, pz, serverIdx);
    const QString proxyUrl = travel::ui::serverTileUrl(QStringLiteral("amapsat"), ptx, pty, pz);
    const QString firstUrl = proxyUrl.isEmpty() ? directUrl : proxyUrl;
    const QString fallbackUrl = proxyUrl.isEmpty() ? QString() : directUrl;

    auto startAncestorRequest = [this, cacheFile, zoom, tx, ty, targetItem, gen, depth](
                                    const QString& reqUrl, const QString& nextFallback) {
        auto onImageReady = [this, cacheFile, zoom, tx, ty, targetItem, gen, depth](const QImage& img) {
            if (gen != tileGen_) return;
            img.save(cacheFile, "PNG");
            if (isPlaceholderTile(img)) {
                // 父层也是占位图，继续往上退。
                fetchSatelliteAncestor(zoom, tx, ty, 0, 0, targetItem, gen, depth + 1);
                return;
            }
            const int shift = depth;
            const int subX = tx - ((tx >> shift) << shift);
            const int subY = ty - ((ty >> shift) << shift);
            const int n = 1 << shift;
            const int cell = std::max(1, img.width() / n);
            QImage crop = img.copy(QRect(subX * cell, subY * cell, cell, cell));
            if (crop.isNull()) {
                targetItem->setVisible(false);
                ++loadedTiles_;
                return;
            }
            if (crop.width() != 256 || crop.height() != 256) {
                crop = crop.scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            targetItem->setPixmap(QPixmap::fromImage(crop));
            targetItem->setVisible(true);
            ++loadedTiles_;
        };

        QNetworkRequest req{QUrl(reqUrl)};
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0"));
        QNetworkReply* reply = net_->get(req);
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, nextFallback, gen, onImageReady]() {
            reply->deleteLater();
            if (gen != tileGen_) return;
            if (reply->error() == QNetworkReply::NoError) {
                const QImage img = QImage::fromData(reply->readAll());
                if (!img.isNull()) {
                    onImageReady(img);
                    return;
                }
            }
            if (!nextFallback.isEmpty()) {
                QNetworkRequest fbReq{QUrl(nextFallback)};
                fbReq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0"));
                QNetworkReply* fbReply = net_->get(fbReq);
                connect(fbReply, &QNetworkReply::finished, this, [fbReply, gen, this, onImageReady]() {
                    fbReply->deleteLater();
                    if (gen != tileGen_) return;
                    if (fbReply->error() != QNetworkReply::NoError) return;
                    const QImage img = QImage::fromData(fbReply->readAll());
                    if (!img.isNull()) onImageReady(img);
                });
            }
        });
    };
    startAncestorRequest(firstUrl, fallbackUrl);
}

void MapView::loadRoadSkeletonOnly() {
    double gcjLat = 0.0;
    double gcjLon = 0.0;
    int zoom = 16;
    if (!currentSiteGeo(gcjLat, gcjLon, zoom)) return;

    double fracX = 0.0, fracY = 0.0;
    latLonToFracTileXY(gcjLat, gcjLon, zoom, fracX, fracY);
    const int startX = static_cast<int>(std::floor(fracX - kGridX * 0.5 + 0.5));
    const int startY = static_cast<int>(std::floor(fracY - kGridY * 0.5 + 0.5));

    const int gen = tileGen_;
    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
    if (extractedKey_ == curKey) return;  // 本站点已提取过，无需重复下载

    // 这条路径只喂提取器、不铺可见瓦片：路网随后成为矢量底图的世界基准，
    // 因此原点保持 (0,0)，不做平移。
    stitchedRoadOrigin_ = QPointF(0.0, 0.0);
    stitchedRoadMpp_ = metersPerPx_;
    stitchedRoadImage_ = QImage(kGridX * 256, kGridY * 256, QImage::Format_ARGB32);
    stitchedRoadImage_.fill(Qt::transparent);
    stitchedRoadDone_ = 0;
    stitchedRoadTotal_ = kGridX * kGridY;
    pendingTiles_ = kGridX * kGridY;
    loadedTiles_ = 0;

    QDir().mkpath(QStringLiteral("cache/tiles"));

    for (int gy = 0; gy < kGridY; ++gy) {
        for (int gx = 0; gx < kGridX; ++gx) {
            const int tx = startX + gx;
            const int ty = startY + gy;
            const int serverIdx = ((tx + ty) & 3) + 1;
            const QString roadUrl = QStringLiteral(
                                        "https://webst0%1.is.autonavi.com/appmaptile?"
                                        "style=8&ltype=2&x=%2&y=%3&z=%4")
                                        .arg(serverIdx).arg(tx).arg(ty).arg(zoom);
            // targetItem = nullptr：只喂给提取器，不生成可见像素瓦片。
            fetchSingleTile(QStringLiteral("amaproad"), roadUrl, tx, ty, zoom, gx, gy,
                            true, nullptr, gen);
        }
    }
}

void MapView::loadRealLanduseOnly() {
    if (layerMode_ != MapLayerMode::Amap2D || service_ == nullptr) return;
    double gcjLat = 0.0;
    double gcjLon = 0.0;
    int zoom = 16;
    if (!currentSiteGeo(gcjLat, gcjLon, zoom)) return;

    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
    if (extractedLanduseKey_ == curKey && tileSource_.hasRealLanduse()) return;

    // 切换到了新站点：先清空旧站点的真实区块，避免旧站点的湖泊/绿地残留
    if (extractedLanduseKey_ != curKey) {
        tileSource_.clearRealLanduse();
    }

    double fracX = 0.0, fracY = 0.0;
    latLonToFracTileXY(gcjLat, gcjLon, zoom, fracX, fracY);
    const int startX = static_cast<int>(std::floor(fracX - kGridX * 0.5 + 0.5));
    const int startY = static_cast<int>(std::floor(fracY - kGridY * 0.5 + 0.5));

    const int gen = tileGen_;
    stitchedLanduseMpp_ = metersPerPx_;
    stitchedLanduseImage_ = QImage(kGridX * 256, kGridY * 256, QImage::Format_ARGB32);
    stitchedLanduseImage_.fill(Qt::transparent);
    stitchedLanduseDone_ = 0;
    stitchedLanduseTotal_ = kGridX * kGridY;

    QDir().mkpath(QStringLiteral("cache/tiles"));

    auto finishOneTile = [this, gen, curKey](int gx, int gy, const QImage& img) {
        if (gen != tileGen_ || layerMode_ != MapLayerMode::Amap2D) return;
        if (!img.isNull()) {
            QPainter p(&stitchedLanduseImage_);
            p.drawImage(gx * 256, gy * 256, img);
            p.end();
        }
        ++stitchedLanduseDone_;
        if (stitchedLanduseDone_ >= stitchedLanduseTotal_) {
            QVector<travel::ui::ExtractedLandusePolygon> polys =
                travel::ui::MapLanduseExtractor::extractFromAmap2D(
                    stitchedLanduseImage_, stitchedLanduseMpp_, QPointF(0.0, 0.0));
            extractedLanduseKey_ = curKey;
            tileSource_.setRealLanduse(std::move(polys), curKey);
            ++graphRevision_;
            if (vectorLayer_ != nullptr) {
                vectorLayer_->invalidateTiles();
                refreshVectorTiles();
            }
        }
    };

    for (int gy = 0; gy < kGridY; ++gy) {
        for (int gx = 0; gx < kGridX; ++gx) {
            const int tx = startX + gx;
            const int ty = startY + gy;
            const QString layerKey = QStringLiteral("amapvec");
            const QString cacheFile = tileCachePath(layerKey, zoom, tx, ty);
            if (QFile::exists(cacheFile)) {
                QImage cached(cacheFile);
                if (!cached.isNull()) {
                    finishOneTile(gx, gy, cached);
                    continue;
                }
            }

            const int serverIdx = ((tx + ty) & 3) + 1;
            const QString directUrl = travel::ui::amapVectorTileUrl(tx, ty, zoom, serverIdx);
            const QString proxyUrl = travel::ui::serverTileUrl(layerKey, tx, ty, zoom);
            const QString primaryUrl = proxyUrl.isEmpty() ? directUrl : proxyUrl;
            const QString fallbackUrl = proxyUrl.isEmpty() ? QString() : directUrl;

            QNetworkRequest req{QUrl(primaryUrl)};
            req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
            QNetworkReply* reply = net_->get(req);
            connect(reply, &QNetworkReply::finished, this,
                    [this, reply, cacheFile, fallbackUrl, gen, gx, gy, finishOneTile]() {
                QImage img;
                if (reply->error() == QNetworkReply::NoError) {
                    const QByteArray data = reply->readAll();
                    if (img.loadFromData(data)) {
                        QFile out(cacheFile);
                        if (out.open(QIODevice::WriteOnly)) {
                            out.write(data);
                            out.close();
                            pruneTileCacheIfNeeded();
                        }
                    }
                }
                reply->deleteLater();
                if (img.isNull() && !fallbackUrl.isEmpty() && gen == tileGen_) {
                    QNetworkRequest fbReq{QUrl(fallbackUrl)};
                    fbReq.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
                    QNetworkReply* fbReply = net_->get(fbReq);
                    connect(fbReply, &QNetworkReply::finished, this,
                            [fbReply, cacheFile, gx, gy, finishOneTile]() {
                        QImage fbImg;
                        if (fbReply->error() == QNetworkReply::NoError) {
                            const QByteArray data = fbReply->readAll();
                            if (fbImg.loadFromData(data)) {
                                QFile out(cacheFile);
                                if (out.open(QIODevice::WriteOnly)) {
                                    out.write(data);
                                    out.close();
                                    pruneTileCacheIfNeeded();
                                }
                            }
                        }
                        fbReply->deleteLater();
                        finishOneTile(gx, gy, fbImg);
                    });
                    return;
                }
                finishOneTile(gx, gy, img);
            });
        }
    }
}

void MapView::fetchSingleTile(const QString& layerKey,
                              const QString& url,
                              int tx,
                              int ty,
                              int zoom,
                              int gx,
                              int gy,
                              bool feedExtractor,
                              QGraphicsPixmapItem* targetItem,
                              int gen) {
    const QString cacheFile = tileCachePath(layerKey, zoom, tx, ty);

    auto handleImage = [this, gx, gy, feedExtractor, targetItem, gen, zoom, tx, ty, layerKey](const QImage& img) {
        if (gen != tileGen_) return;
        // 高德在没有影像覆盖的区域会回一张纯色占位图（带「此区域无卫星图」字样）。
        // 把它当真实瓦片贴上去就会整屏发灰，所以先判掉。
        // 占位图判定只对卫星影像有意义：高德在没有影像覆盖的区域会回一张
        // 纯色占位图（带「此区域无卫星图」字样），贴上去就会整屏发灰。
        // 但路网层（amaproad）大片区域本来就是纯透明——那里没有道路是正常的，
        // 若把它也当占位图丢掉，拼图永远凑不满，真实路网提取就再也不触发。
        if (!img.isNull() && layerKey == QStringLiteral("amapsat") && isPlaceholderTile(img)) {
            // 当前层级没有影像：向上取一层的父瓦片，裁出对应四分之一放大贴上去。
            if (targetItem != nullptr) {
                fetchSatelliteAncestor(zoom, tx, ty, gx, gy, targetItem, gen, 1);
                return;
            }
            ++loadedTiles_;
            return;
        }
        if (!img.isNull()) {
            if (targetItem != nullptr) targetItem->setVisible(true);
            if (targetItem != nullptr) {
                targetItem->setPixmap(QPixmap::fromImage(img));
            }
            if (feedExtractor) {
                QPainter painter(&stitchedRoadImage_);
                painter.drawImage(gx * 256, gy * 256, img);
                painter.end();
                ++stitchedRoadDone_;
                if (stitchedRoadDone_ >= stitchedRoadTotal_ && service_ != nullptr) {
                    const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
                    extractedKey_ = curKey;
                    ++graphRevision_;
                    emit roadLayerStitched(stitchedRoadImage_, stitchedRoadMpp_,
                                           stitchedRoadOrigin_,
                                           service_->siteIndex());
                }
            }
        } else if (feedExtractor) {
            ++stitchedRoadDone_;
            if (stitchedRoadDone_ >= stitchedRoadTotal_ && service_ != nullptr) {
                const int curKey = customGeoActive_ ? customExtractCounter_ : service_->siteIndex();
                extractedKey_ = curKey;
                ++graphRevision_;
                emit roadLayerStitched(stitchedRoadImage_, stitchedRoadMpp_,
                                           stitchedRoadOrigin_,
                                           service_->siteIndex());
            }
        }
        ++loadedTiles_;
        if (loadedTiles_ >= pendingTiles_) {
            const QString targetTag = customGeoActive_ ? customGeoName_ : QString::fromStdString(service_->site().name);
            const QString modeName = (layerMode_ == MapLayerMode::AmapSatellite)
                                         ? QStringLiteral("「%1」高德卫星图 · GCJ-02 精准定位").arg(targetTag)
                                         : QStringLiteral("「%1」高德平面图 · GCJ-02 精准定位").arg(targetTag);
            emit tileStatusChanged(modeName);
        }
    };

    if (QFile::exists(cacheFile)) {
        QImage img(cacheFile);
        if (!img.isNull()) {
            handleImage(img);
            return;
        }
    }

    // 优先走自建服务器瓦片代理缓存（47.93.87.66:8710/api/tiles/...），失败时自动回退直连高德
    const QString proxyUrl = travel::ui::serverTileUrl(layerKey, tx, ty, zoom);
    const QString primaryUrl = proxyUrl.isEmpty() ? url : proxyUrl;
    const QString fallbackUrl = proxyUrl.isEmpty() ? QString() : url;

    QNetworkRequest req{QUrl(primaryUrl)};
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, cacheFile, fallbackUrl, gen, handleImage]() {
        QImage img;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            if (img.loadFromData(data)) {
                QFile out(cacheFile);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(data);
                    out.close();  // 先落盘再统计，否则 mtime 与大小可能还没同步
                    // 瓦片缓存只增不减会撑爆磁盘，这里按上限淘汰最旧的那批
                    pruneTileCacheIfNeeded();
                }
            }
        }
        reply->deleteLater();
        if (img.isNull() && !fallbackUrl.isEmpty() && gen == tileGen_) {
            QNetworkRequest fbReq{QUrl(fallbackUrl)};
            fbReq.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
            QNetworkReply* fbReply = net_->get(fbReq);
            connect(fbReply, &QNetworkReply::finished, this, [fbReply, cacheFile, handleImage]() {
                QImage fbImg;
                if (fbReply->error() == QNetworkReply::NoError) {
                    const QByteArray data = fbReply->readAll();
                    if (fbImg.loadFromData(data)) {
                        QFile out(cacheFile);
                        if (out.open(QIODevice::WriteOnly)) {
                            out.write(data);
                            out.close();
                            pruneTileCacheIfNeeded();
                        }
                    }
                }
                fbReply->deleteLater();
                handleImage(fbImg);
            });
            return;
        }
        handleImage(img);
    });
}

QColor MapView::roadColor(double congestion) const {
    const int alpha = (layerMode_ == MapLayerMode::Schematic) ? 245 : 155;
    if (congestion >= 0.72) {
        return QColor(34, 197, 94, alpha);
    }
    if (congestion >= 0.45) {
        return QColor(245, 158, 11, alpha);
    }
    return QColor(239, 68, 68, alpha);
}

double MapView::viewScale() const {
    // 只取缩放分量（本视图始终等比缩放，m11 == m22）。
    const double s = transform().m11();
    return s > 1e-9 ? s : 1e-9;
}

double MapView::pxToScene(double px) const { return px / viewScale(); }

bool MapView::vectorBaseActive() const {
    return layerMode_ == MapLayerMode::Amap2D || layerMode_ == MapLayerMode::Schematic;
}

int MapView::currentTileZoom() const {
    // 真实路网未就绪时用真实瓦片地理范围 mapBounds_，避免受假网格包围盒干扰。
    const QRectF world = roadGraphReady() ? sceneWorldRect() : mapBounds_;
    if (world.isEmpty()) return kVectorZoomMin;
    return chooseTileZoom(world, viewScale());
}

int MapView::currentGraphKey() const {
    // 「★实时定位」没有站点号，用递增的提取序号区分；叠加 graphRevision_ 以保证
    // 同一站点从示意路网切换到真实提取路网时，矢量瓦片缓存立刻失效。
    const int base = customGeoActive_ ? customExtractCounter_
                                      : (service_ != nullptr ? service_->siteIndex() : -1);
    return base * 1024 + (graphRevision_ & 1023);
}

QRectF MapView::sceneWorldRect() const {
    // 场景坐标里节点是 mapPoint(x,y)=(x,-y)。这里只按路网几何求包围盒，
    // **不与栅格用的 mapBounds_ 取并集**：两套坐标系混在一起会把世界矩形撑大
    // 一倍以上，几何被压到角落，看起来就是「底图空白」。
    if (service_ == nullptr) return mapBounds_;
    const ts::DirectedGraph& g = service_->graph();
    if (g.nodeCount() <= 0) return mapBounds_;
    QRectF nodes;
    bool first = true;
    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        const QPointF p = mapPoint(n.x, n.y);
        if (first) {
            nodes = QRectF(p, QSizeF(0.0, 0.0));
            first = false;
        } else {
            const double l = std::min(nodes.left(), p.x());
            const double t = std::min(nodes.top(), p.y());
            const double r = std::max(nodes.right(), p.x());
            const double b = std::max(nodes.bottom(), p.y());
            nodes = QRectF(l, t, r - l, b - t);
        }
    }
    // 注意：不要并把 focusScenePos_ 并进来。它可能来自旧的栅格坐标系（y 为正），
    // 与路网场景坐标（y 为负）混在一起会把世界矩形在纵向上撑大一倍，
    // 节点被挤到一角，放大后视野中心正好落在空白处。焦点本身就是路网上的点，
    // 正常情况下已包含在节点包围盒内。
    // 留一点边距，避免贴边的道路/注记被裁掉
    const double padX = std::max(nodes.width(), 1.0) * 0.08;
    const double padY = std::max(nodes.height(), 1.0) * 0.08;
    nodes = nodes.adjusted(-padX, -padY, padX, padY);
    return nodes;
}

void MapView::syncVectorWorld() {
    // 站点数据（尤其是「真实街道骨架」替换路网后）随时会变，世界矩形必须
    // 跟着当前图重算，否则瓦片仍按旧范围生成，几何会落到视野之外。
    if (vectorLayer_ == nullptr || service_ == nullptr) return;
    // 真实路网未就绪时，保持真实地理瓦片范围 mapBounds_，绝不用假网格包围盒覆盖它
    if (!roadGraphReady()) {
        tileSource_.setGraph(&service_->graph(), mapBounds_, currentGraphKey());
        return;
    }
    const ts::DirectedGraph& g = service_->graph();
    const bool graphChanged =
        (g.nodeCount() != lastSyncedNodes_ || g.edgeCount() != lastSyncedEdges_);
    if (graphChanged) {
        ++graphRevision_;
        lastSyncedNodes_ = g.nodeCount();
        lastSyncedEdges_ = g.edgeCount();
    }
    const QRectF world = sceneWorldRect();
    if (world.isEmpty()) return;
    const bool worldChanged = (world != mapBounds_);
    mapBounds_ = world;
    tileSource_.setGraph(&g, world, currentGraphKey());
    if (worldChanged) {
        vectorLayer_->setWorldRect(world);
        const QRectF padded = panSceneRect(world);
        if (scene_->sceneRect() != padded) {
            scene_->setSceneRect(padded);
        }
    } else if (graphChanged) {
        vectorLayer_->invalidateTiles();
    }
}

void MapView::refreshVectorTiles() {
    if (vectorLayer_ == nullptr) return;
    syncVectorWorld();
    const int want = currentTileZoom();
    if (want != activeTileZoom_) {
        vectorLayer_->setStyle(MapStyle::forZoom(want));
        activeTileZoom_ = want;
    }
    const QRectF visible = mapToScene(viewport()->rect()).boundingRect();
    vectorLayer_->refreshTiles(viewScale(), visible);
}

void MapView::refreshRasterTiles() {
    // 卫星影像是位图，无法矢量重绘；唯一能把「放大后模糊」压下去的办法是
    // 随视图比例切换到更高层级的影像瓦片。这里按当前 viewScale 反推每像素
    // 代表多少米，再换算成合适的瓦片层级（256*mpp*viewScale ≈ 256px）。
    if (layerMode_ != MapLayerMode::AmapSatellite) return;
    if (service_ == nullptr && !customGeoActive_) return;
    if (activeRasterZoom_ < 0) return;

    double gcjLat = 0.0, gcjLon = 0.0;
    int baseZoom = 16;
    if (!currentSiteGeo(gcjLat, gcjLon, baseZoom)) return;
    const double vs = viewScale();
    if (vs <= 0.0) return;

    const double rawLevel = std::log2(std::max(1e-9, 156543.03392 * std::cos(gcjLat * kPi / 180.0) * vs));
    int want = static_cast<int>(std::lround(rawLevel));
    // 下界固定在站点基准层级（再低只会更糊）；上界是「高德影像实际存在的最高层级」。
    // 超过 18 级高德返回的是「此区域无卫星图」占位图（实测 z19 整块只有 49 种颜色），
    // 再往上取只会得到一片灰，所以必须夹住。
    want = clampRasterZoom(want, rasterBaseZoom_);
    if (want == activeRasterZoom_) {
        // 即使层级没变，平移或小幅缩出后视口可能超出当前已铺影像网格，需按可见区补铺。
        const QRectF vis = mapToScene(viewport()->rect()).boundingRect();
        if (rasterTileWorld_.isEmpty() || !rasterTileWorld_.contains(vis)) {
            ++tileGen_;
            for (QGraphicsItem* it : tileItems_) {
                scene_->removeItem(it);
                delete it;
            }
            tileItems_.clear();
            layoutRasterGrid(want, false);
        }
        return;
    }

    // 先递增代号，让换级前发出、尚未回来的请求在 handleImage 里被丢弃，
    // 否则它们会往即将销毁的图元里写像素。
    ++tileGen_;
    for (QGraphicsItem* it : tileItems_) {
        scene_->removeItem(it);
        delete it;
    }
    tileItems_.clear();

    activeRasterZoom_ = want;
    layoutRasterGrid(want, false);
}

void MapView::clearPoiLabelTiles() {
    ++poiLabelGen_;
    if (poiLabelClipItem_ != nullptr) {
        if (scene_ != nullptr) scene_->removeItem(poiLabelClipItem_);
        delete poiLabelClipItem_;  // 自动销毁所有子瓦片图元
        poiLabelClipItem_ = nullptr;
    } else {
        for (QGraphicsItem* it : poiLabelTileItems_) {
            if (scene_ != nullptr) scene_->removeItem(it);
            delete it;
        }
    }
    poiLabelTileItems_.clear();
    activePoiLabelZoom_ = -1;
    poiLabelWorld_ = QRectF();
}

void MapView::refreshPoiLabelTiles(bool forceReload) {
    // 仅在「高德平面图」与「纯路网」模式下同步叠加卫星图同源的高德真实地点标签层（style=8&ltype=4）；
    // 严格裁剪在景区/校园边界 mapBounds_ 内，范围之外不加载也不显示任何标签。
    if (layerMode_ != MapLayerMode::Amap2D && layerMode_ != MapLayerMode::Schematic) {
        if (poiLabelClipItem_ != nullptr || !poiLabelTileItems_.isEmpty()) clearPoiLabelTiles();
        return;
    }
    if (!poiBaseReady_ || scene_ == nullptr || poiBaseCellW_ <= 1e-6 || mapBounds_.isEmpty()) return;

    double gcjLat = 0.0, gcjLon = 0.0;
    int baseZoom = poiBaseZoom_;
    if (!currentSiteGeo(gcjLat, gcjLon, baseZoom)) return;
    const double vs = viewScale();
    if (vs <= 0.0) return;

    const double rawLevel =
        std::log2(std::max(1e-9, 156543.03392 * std::cos(gcjLat * kPi / 180.0) * vs));
    int want = static_cast<int>(std::lround(rawLevel));
    want = std::clamp(want, poiBaseZoom_, 18);

    // 仅计算当前视口与景区/校园有效范围的交集，范围之外不拉取任何标签瓦片
    const QRectF vis = mapToScene(viewport()->rect()).boundingRect();
    const QRectF need = vis.intersected(mapBounds_);
    if (need.isEmpty()) {
        clearPoiLabelTiles();
        return;
    }
    if (!forceReload && want == activePoiLabelZoom_ && poiLabelClipItem_ != nullptr &&
        poiLabelClipItem_->rect() == mapBounds_ && !poiLabelWorld_.isEmpty() &&
        poiLabelWorld_.contains(need)) {
        return;
    }

    clearPoiLabelTiles();
    activePoiLabelZoom_ = want;
    const int gen = poiLabelGen_;

    // 创建严格裁剪到景区/校园范围 mapBounds_ 的容器，跨边界的瓦片超出部分将被精确裁除
    poiLabelClipItem_ = new QGraphicsRectItem(mapBounds_);
    poiLabelClipItem_->setPen(Qt::NoPen);
    poiLabelClipItem_->setBrush(Qt::NoBrush);
    poiLabelClipItem_->setFlag(QGraphicsItem::ItemClipsChildrenToShape, true);
    poiLabelClipItem_->setAcceptedMouseButtons(Qt::NoButton);
    poiLabelClipItem_->setZValue(1.6);  // 位于区块与路网之上，基础设施图标与起终点图钉之下
    poiLabelClipItem_->setOpacity(0.92);
    scene_->addItem(poiLabelClipItem_);

    const double ratio = std::pow(2.0, want - poiBaseZoom_);
    const double cellW = poiBaseCellW_ / ratio;
    if (cellW <= 1e-6) return;

    const double leftFracBase = poiBaseStartX_ + need.left() / poiBaseCellW_;
    const double rightFracBase = poiBaseStartX_ + need.right() / poiBaseCellW_;
    const double topFracBase = poiBaseStartY_ + need.top() / poiBaseCellW_;
    const double bottomFracBase = poiBaseStartY_ + need.bottom() / poiBaseCellW_;

    int tx0 = static_cast<int>(std::floor(leftFracBase * ratio));
    int tx1 = static_cast<int>(std::floor(rightFracBase * ratio));
    int ty0 = static_cast<int>(std::floor(topFracBase * ratio));
    int ty1 = static_cast<int>(std::floor(bottomFracBase * ratio));

    // 限制单屏最多 8x8 张标注瓦片，避免极端缩小时请求爆炸
    constexpr int kMaxSpan = 8;
    if (tx1 - tx0 + 1 > kMaxSpan) {
        const int mid = (tx0 + tx1) / 2;
        tx0 = mid - kMaxSpan / 2;
        tx1 = tx0 + kMaxSpan - 1;
    }
    if (ty1 - ty0 + 1 > kMaxSpan) {
        const int mid = (ty0 + ty1) / 2;
        ty0 = mid - kMaxSpan / 2;
        ty1 = ty0 + kMaxSpan - 1;
    }

    const int maxTile = (1 << want) - 1;
    tx0 = std::clamp(tx0, 0, maxTile);
    tx1 = std::clamp(tx1, 0, maxTile);
    ty0 = std::clamp(ty0, 0, maxTile);
    ty1 = std::clamp(ty1, 0, maxTile);

    const double worldLeft = (static_cast<double>(tx0) / ratio - poiBaseStartX_) * poiBaseCellW_;
    const double worldTop = (static_cast<double>(ty0) / ratio - poiBaseStartY_) * poiBaseCellW_;
    poiLabelWorld_ = QRectF(worldLeft, worldTop,
                            (tx1 - tx0 + 1) * cellW,
                            (ty1 - ty0 + 1) * cellW);

    QDir().mkpath(QStringLiteral("cache/tiles"));
    const double itemScale = cellW / 256.0;

    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            auto* item = new QGraphicsPixmapItem(poiLabelClipItem_);
            item->setTransformationMode(Qt::SmoothTransformation);
            item->setAcceptedMouseButtons(Qt::NoButton);
            item->setScale(itemScale);
            const double sx = (static_cast<double>(tx) / ratio - poiBaseStartX_) * poiBaseCellW_;
            const double sy = (static_cast<double>(ty) / ratio - poiBaseStartY_) * poiBaseCellW_;
            item->setPos(sx, sy);
            item->setVisible(false);
            poiLabelTileItems_.append(item);

            const QString layerKey = QStringLiteral("amappoi");
            const QString cacheFile = tileCachePath(layerKey, want, tx, ty);
            if (QFile::exists(cacheFile)) {
                QImage cached(cacheFile);
                if (!cached.isNull()) {
                    item->setPixmap(QPixmap::fromImage(adaptPoiLabelForTheme(cached)));
                    item->setVisible(true);
                    continue;
                }
            }

            const int serverIdx = ((tx + ty) & 3) + 1;
            const QString directUrl = travel::ui::amapPoiLabelTileUrl(tx, ty, want, serverIdx);
            const QString proxyUrl = travel::ui::serverTileUrl(layerKey, tx, ty, want);
            const QString primaryUrl = proxyUrl.isEmpty() ? directUrl : proxyUrl;
            const QString fallbackUrl = proxyUrl.isEmpty() ? QString() : directUrl;

            QNetworkRequest req{QUrl(primaryUrl)};
            req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
            QNetworkReply* reply = net_->get(req);
            connect(reply, &QNetworkReply::finished, this,
                    [this, reply, cacheFile, fallbackUrl, item, gen]() {
                QImage img;
                if (reply->error() == QNetworkReply::NoError) {
                    const QByteArray data = reply->readAll();
                    if (img.loadFromData(data)) {
                        QFile out(cacheFile);
                        if (out.open(QIODevice::WriteOnly)) {
                            out.write(data);
                            out.close();
                            pruneTileCacheIfNeeded();
                        }
                    }
                }
                reply->deleteLater();
                if (gen != poiLabelGen_) return;
                if (img.isNull() && !fallbackUrl.isEmpty()) {
                    QNetworkRequest fbReq{QUrl(fallbackUrl)};
                    fbReq.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystem/1.0");
                    QNetworkReply* fbReply = net_->get(fbReq);
                    connect(fbReply, &QNetworkReply::finished, this,
                            [this, fbReply, cacheFile, item, gen]() {
                        QImage fbImg;
                        if (fbReply->error() == QNetworkReply::NoError) {
                            const QByteArray data = fbReply->readAll();
                            if (fbImg.loadFromData(data)) {
                                QFile out(cacheFile);
                                if (out.open(QIODevice::WriteOnly)) {
                                    out.write(data);
                                    out.close();
                                    pruneTileCacheIfNeeded();
                                }
                            }
                        }
                        fbReply->deleteLater();
                        if (gen != poiLabelGen_ || fbImg.isNull()) return;
                        item->setPixmap(QPixmap::fromImage(adaptPoiLabelForTheme(fbImg)));
                        item->setVisible(true);
                    });
                    return;
                }
                if (!img.isNull()) {
                    item->setPixmap(QPixmap::fromImage(adaptPoiLabelForTheme(img)));
                    item->setVisible(true);
                }
            });
        }
    }
}

void MapView::refreshZoomDependentOverlays() {
    // 叠加层（节点、图钉、路径）的线宽/字号按屏幕像素给定，
    // 视图缩放变化后必须重算一次，否则会跟着视图一起膨胀。
    // 注意：卫星模式下 vectorLayer_ 为空，但图钉/节点同样是按屏幕像素定尺的，
    // 不能因此跳过重绘，否则放大后图钉会被拉成巨大的徽章。
    if (service_ == nullptr && vectorLayer_ == nullptr) return;
    redrawGraphOverlay();
}

void MapView::drawRoads() {
    // 矢量底图模式下道路由 LocalTileLayer 在设备坐标系现画（线宽为屏幕像素、
    // 任意放大倍数都重新栅格化），这里不再重复画场景单位的路网。
    if (vectorBaseActive() && vectorLayer_ != nullptr) return;
    const ts::DirectedGraph& g = service_->graph();
    const bool realMap = (layerMode_ != MapLayerMode::Schematic);
    // 屏幕像素 -> 场景单位：下面所有 5.2 / 3.2 / 2.5 / 1.5 都是「屏幕像素」，
    // 乘 s 换成场景单位后，屏幕上看到的线宽恒为这些像素值，不随缩放膨胀。
    const double s = pxToScene(1.0);

    for (int e = 0; e < g.edgeCount(); ++e) {
        const auto& edge = g.edge(e);
        const auto& a = g.node(edge.u);
        const auto& b = g.node(edge.v);
        const QLineF seg(mapPoint(a.x, a.y), mapPoint(b.x, b.y));
        const bool mainRoad = (edge.mask & ts::kModeShuttle) != 0;

        if (!realMap) {
            QPen casingPen(mapSkin(mainRoad ? QColor(255, 255, 255) : QColor(226, 232, 240)));
            casingPen.setWidthF((mainRoad ? 5.2 : 3.2) * s);
            casingPen.setCapStyle(Qt::RoundCap);
            auto* casing = scene_->addLine(seg, casingPen);
            casing->setZValue(-2);
            casing->setVisible(showRoadOverlay_);
            roadCasingItems_.append(casing);
        }

        QPen fillPen(roadColor(g.congestion(e, clock_)));
        fillPen.setWidthF((mainRoad ? 2.5 : 1.5) * s);
        fillPen.setCapStyle(Qt::RoundCap);
        auto* item = scene_->addLine(seg, fillPen);
        item->setZValue(0);
        item->setVisible(showRoadOverlay_);
        roadItems_.append(item);
    }
}

void MapView::drawNodes() {
    const ts::DirectedGraph& g = service_->graph();
    // 屏幕像素 -> 场景单位：点位半径与文字大小按屏幕像素给定，放大后不膨胀。
    const double s = pxToScene(1.0);
    // 矢量底图模式下文字注记由 LocalTileLayer 统一排布（带避让），
    // 这里只保留可点击的节点圆点，不再重复画会叠压的文字。
    const bool drawText = !(vectorBaseActive() && vectorLayer_ != nullptr);
    QFont labelFont(QStringLiteral("Microsoft YaHei UI"));
    // 字号同样按屏幕像素给定：把 10px 折算成场景单位，放大后屏幕上仍是 10px。
    labelFont.setPixelSize(std::max(1, static_cast<int>(std::lround(pxToScene(10.0)))));
    labelFont.setWeight(QFont::DemiBold);
    const QFontMetricsF fm(labelFont);

    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        if (n.kind == ts::NodeKind::Intersection) continue;
        // 高德平面图下基础设施由 FacilityMarkerItem 矢量图标绘制（零缩放重建），此处跳过普通黄点
        if (n.kind == ts::NodeKind::Facility && layerMode_ == MapLayerMode::Amap2D) continue;
        if (n.kind == ts::NodeKind::Facility && !showFacilityLabels_) continue;

        const QPointF p = mapPoint(n.x, n.y);
        QColor fill(249, 115, 22);
        double radius = 5.6 * s;
        switch (n.kind) {
            case ts::NodeKind::Attraction: fill = QColor(249, 115, 22); radius = 5.8 * s; break;
            case ts::NodeKind::Teaching: fill = QColor(37, 99, 235); radius = 5.6 * s; break;
            case ts::NodeKind::Library: fill = QColor(29, 78, 216); radius = 5.8 * s; break;
            case ts::NodeKind::Facility: fill = QColor(234, 179, 8); radius = 4.2 * s; break;
            default: fill = QColor(14, 165, 233); radius = 5.0 * s; break;
        }

        auto* pad = scene_->addEllipse(p.x() - radius - 2.2 * s, p.y() - radius - 2.2 * s,
                                       (radius + 2.2 * s) * 2, (radius + 2.2 * s) * 2,
                                       Qt::NoPen, QBrush(QColor(fill.red(), fill.green(), fill.blue(), 70)));
        pad->setZValue(1);
        nodeItems_.append(pad);

        auto* dot = scene_->addEllipse(p.x() - radius, p.y() - radius, radius * 2, radius * 2,
                                       QPen(QColor(255, 255, 255), 1.6 * s), QBrush(fill));
        dot->setZValue(2);
        dot->setData(kNodeRole, i);
        dot->setToolTip(QString::fromStdString(n.name));
        nodeItems_.append(dot);

        const QString text = QString::fromStdString(n.name);
        // 若与顶部醒目的红色星标目标景点重合，仅保留可点击节点圆点，避免文字叠压
        if (!drawText) continue;
        if (hasFocusPos_ &&
            std::hypot(p.x() - focusScenePos_.x(), p.y() - focusScenePos_.y()) < pxToScene(58.0)) {
            continue;
        }
        const QRectF tr = fm.boundingRect(text);
        const QPointF pos(p.x() + radius + 3.5 * s, p.y() - tr.height() * 0.55);

        QPainterPath pill;
        pill.addRoundedRect(pos.x() - 3.5 * s, pos.y() - 1.5 * s,
                            tr.width() + 7.0 * s, tr.height() + 3.0 * s, 4.0 * s, 4.0 * s);
        auto* bg = scene_->addPath(pill, QPen(QColor(15, 23, 42, 85), 0.7 * s),
                                   QBrush(QColor(255, 255, 255, 236)));
        bg->setZValue(3);
        bg->setData(kNodeRole, i);
        nodeItems_.append(bg);

        auto* label = scene_->addSimpleText(text, labelFont);
        label->setBrush(QColor(15, 23, 42));
        label->setPos(pos);
        label->setZValue(3.5);
        label->setData(kNodeRole, i);
        nodeItems_.append(label);
    }
}

void MapView::drawFocusLandmark() {
    for (QGraphicsItem* it : focusItems_) {
        scene_->removeItem(it);
        delete it;
    }
    focusItems_.clear();
    if (!hasFocusPos_ || service_ == nullptr) return;

    const QString labelText = customGeoActive_
                                  ? (QStringLiteral("★ ") + customGeoName_)
                                  : (QStringLiteral("★ ") + QString::fromStdString(service_->site().name));
    const double s = pxToScene(1.0);  // 屏幕像素 -> 场景单位：星标尺寸不随缩放膨胀
    const QPointF p = focusScenePos_;

    // 醒目的高德目标景点发光定位圆环
    auto* outerRing = scene_->addEllipse(p.x() - 18 * s, p.y() - 18 * s, 36 * s, 36 * s,
                                         QPen(QColor(245, 158, 11, 210), 2.0 * s),
                                         QBrush(QColor(245, 158, 11, 45)));
    outerRing->setZValue(6.0);
    focusItems_.append(outerRing);

    auto* pin = scene_->addPath(makePinPath(13.5 * s), QPen(QColor(255, 255, 255), 2.4 * s),
                                QBrush(QColor(220, 38, 38)));
    pin->setPos(p);
    pin->setZValue(8.0);
    focusItems_.append(pin);

    QFont starFont(QStringLiteral("Microsoft YaHei UI"));
    starFont.setPixelSize(std::max(1, static_cast<int>(std::lround(pxToScene(13.0)))));
    starFont.setWeight(QFont::Bold);
    auto* star = scene_->addSimpleText(QStringLiteral("★"), starFont);
    star->setBrush(QColor(254, 240, 138));
    const QRectF sr = star->boundingRect();
    star->setPos(p.x() - sr.width() * 0.5, p.y() - 19.5 * s - sr.height() * 0.5);
    star->setZValue(8.2);
    focusItems_.append(star);

    // 醒目深红底白字地标铭牌
    QFont badgeFont(QStringLiteral("Microsoft YaHei UI"));
    badgeFont.setPixelSize(std::max(1, static_cast<int>(std::lround(pxToScene(13.0)))));
    badgeFont.setWeight(QFont::Bold);
    QFontMetricsF fm(badgeFont);
    const QRectF tr = fm.boundingRect(labelText);
    const QPointF bPos(p.x() - tr.width() * 0.5, p.y() + 10.0 * s);

    QPainterPath pill;
    pill.addRoundedRect(bPos.x() - 8.0 * s, bPos.y() - 3.0 * s,
                        tr.width() + 16.0 * s, tr.height() + 6.0 * s, 6.0 * s, 6.0 * s);
    auto* bg = scene_->addPath(pill, QPen(QColor(255, 255, 255, 240), 1.8 * s),
                               QBrush(QColor(185, 28, 28, 238)));
    bg->setZValue(8.1);
    focusItems_.append(bg);

    auto* lbl = scene_->addSimpleText(labelText, badgeFont);
    lbl->setBrush(QColor(255, 255, 255));
    lbl->setPos(bPos);
    lbl->setZValue(8.3);
    focusItems_.append(lbl);
}

void MapView::drawSelection() {
    for (QGraphicsItem* item : selectionItems_) {
        scene_->removeItem(item);
        delete item;
    }
    selectionItems_.clear();
    if (service_ == nullptr) return;
    const ts::DirectedGraph& g = service_->graph();
    const double s = pxToScene(1.0);  // 屏幕像素 -> 场景单位：起终点图钉不随缩放膨胀

    auto addPin = [&](const QPointF& p, const QColor& color, const QString& badgeText) {
        auto* shadow = scene_->addEllipse(p.x() - 7 * s, p.y() - 3 * s, 14 * s, 6 * s, Qt::NoPen,
                                          QBrush(QColor(15, 23, 42, 95)));
        shadow->setZValue(6.8);
        selectionItems_.append(shadow);

        auto* pin = scene_->addPath(makePinPath(12.0 * s), QPen(QColor(255, 255, 255), 2.2 * s),
                                    QBrush(color));
        pin->setPos(p);
        pin->setZValue(7.0);
        selectionItems_.append(pin);

        QFont f(QStringLiteral("Microsoft YaHei UI"));
        f.setPixelSize(std::max(1, static_cast<int>(std::lround(pxToScene(11.0)))));
        f.setWeight(QFont::Bold);
        auto* txt = scene_->addSimpleText(badgeText, f);
        txt->setBrush(QColor(255, 255, 255));
        const QRectF br = txt->boundingRect();
        txt->setPos(p.x() - br.width() * 0.5, p.y() - 17.5 * s - br.height() * 0.5);
        txt->setZValue(7.2);
        selectionItems_.append(txt);
    };

    if (start_ >= 0 && start_ < g.nodeCount()) {
        const auto& n = g.node(start_);
        addPin(mapPoint(n.x, n.y), QColor(16, 185, 129), QStringLiteral("起"));
    }
    for (int i = 0; i < targets_.size(); ++i) {
        const ts::NodeId id = targets_[i];
        if (id < 0 || id >= g.nodeCount()) continue;
        const auto& n = g.node(id);
        const QString lbl = (targets_.size() == 1) ? QStringLiteral("终") : QString::number(i + 1);
        addPin(mapPoint(n.x, n.y), QColor(239, 68, 68), lbl);
    }
}

void MapView::clearOverlay() {
    for (QGraphicsItem* item : pathItems_) {
        scene_->removeItem(item);
        delete item;
    }
    pathItems_.clear();
    hasRoute_ = false;
    routePath_.clear();
}

// 缩放后重建叠加层时复现路线。绕开 drawRouteRibbon 里的 clearOverlay：
// 那条路径会把缓存清掉，导致路线只能画一次。
void MapView::redrawCachedRoute() {
    if (!hasRoute_ || routePath_.size() < 2 || service_ == nullptr) return;
    const ts::ArrayList<ts::NodeId> path = routePath_;
    const QColor core = routeCore_;
    const QColor halo = routeHalo_;
    drawRouteRibbon(path, core, halo);
}

void MapView::drawRouteRibbon(const ts::ArrayList<ts::NodeId>& path,
                              const QColor& coreColor,
                              const QColor& haloColor) {
    clearOverlay();
    // 缓存本次路线，缩放重建叠加层时由 redrawCachedRoute() 复现。
    routePath_ = path;
    routeCore_ = coreColor;
    routeHalo_ = haloColor;
    hasRoute_ = path.size() >= 2 && service_ != nullptr;
    if (!hasRoute_) return;
    const ts::DirectedGraph& g = service_->graph();
    const double s = pxToScene(1.0);  // 屏幕像素 -> 场景单位：路径缎带宽度不随缩放膨胀

    // ---- 双向重叠消解 ----
    // 往返路线会沿同一条路正反各走一遍，两段缎带完全重合、无法区分。
    // 做法：对有反向孪生段的线段，沿「行进方向右侧」横向偏移一个常量。
    // 因为反向线段的垂直向量自动取反，同一规则会把两个方向推到路的两侧，
    // 天然互不重叠，也不需要知道道路实际宽度。
    std::vector<QPointF> pts;
    pts.reserve(static_cast<size_t>(path.size()));
    for (int i = 0; i < path.size(); ++i) {
        const auto& n = g.node(path[i]);
        pts.push_back(mapPoint(n.x, n.y));
    }

    // 统计无向线段出现次数：出现 >= 2 次说明这条路被正反各走了一遍。
    std::map<std::pair<int, int>, int> segCount;
    for (int i = 0; i + 1 < path.size(); ++i) {
        const int a = path[i], b = path[i + 1];
        segCount[std::make_pair(std::min(a, b), std::max(a, b))]++;
    }
    const double laneOffset = 3.4 * s;  // 屏幕像素 -> 场景单位

    // 每段是否与反向孪生段重叠。
    auto isDuplex = [&](int i) {
        const int a = path[i], b = path[i + 1];
        const auto key = std::make_pair(std::min(a, b), std::max(a, b));
        const auto it = segCount.find(key);
        return it != segCount.end() && it->second >= 2;
    };
    // 线段 i 的平移量（纯横向）：返回的是要叠加到两个端点上的偏移向量。
    auto offsetFor = [&](int i, QPointF* delta) {
        if (!isDuplex(i)) {
            *delta = QPointF(0.0, 0.0);
            return;
        }
        const QPointF a = pts[static_cast<size_t>(i)];
        const QPointF b = pts[static_cast<size_t>(i + 1)];
        const double dx = b.x() - a.x();
        const double dy = b.y() - a.y();
        const double len = std::hypot(dx, dy);
        if (len < 1e-9) {
            *delta = QPointF(0.0, 0.0);
            return;
        }
        // 行进方向右侧：单位法向量 (-dy, dx) / len 即逆时针转 90°
        *delta = QPointF(-dy / len * laneOffset, dx / len * laneOffset);
    };

    QPainterPath pp;
    {
        bool subOpen = false;
        QPointF prevDelta(0.0, 0.0);
        for (int i = 0; i + 1 < path.size(); ++i) {
            QPointF d(0.0, 0.0);
            offsetFor(i, &d);
            const QPointF a = pts[static_cast<size_t>(i)] + d;
            const QPointF b = pts[static_cast<size_t>(i + 1)] + d;
            // 偏移量相同则延续同一条子路径，保证圆角连接连续。
            if (!subOpen || (d - prevDelta).manhattanLength() > 1e-6) {
                pp.moveTo(a);
                subOpen = true;
            }
            pp.lineTo(b);
            prevDelta = d;
        }
    }

    auto* halo = scene_->addPath(pp, QPen(haloColor, 13.0 * s, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    halo->setZValue(4.5);
    pathItems_.append(halo);

    auto* border = scene_->addPath(pp, QPen(QColor(255, 255, 255, 245), 8.2 * s, Qt::SolidLine,
                                            Qt::RoundCap, Qt::RoundJoin));
    border->setZValue(4.8);
    pathItems_.append(border);

    auto* core = scene_->addPath(pp, QPen(coreColor, 5.2 * s, Qt::SolidLine,
                                          Qt::RoundCap, Qt::RoundJoin));
    core->setZValue(5.0);
    pathItems_.append(core);

    double accDist = 0.0;
    const double arrowStep = 45.0 * s;
    for (int i = 0; i + 1 < path.size(); ++i) {
        QPointF d(0.0, 0.0);
        offsetFor(i, &d);
        const QPointF a = mapPoint(g.node(path[i]).x, g.node(path[i]).y) + d;
        const QPointF b = mapPoint(g.node(path[i + 1]).x, g.node(path[i + 1]).y) + d;
        const double dx = b.x() - a.x();
        const double dy = b.y() - a.y();
        const double len = std::hypot(dx, dy);
        accDist += len;
        if (len < 8.0 * s || accDist < arrowStep) continue;
        accDist = 0.0;

        const QPointF mid((a.x() + b.x()) * 0.5, (a.y() + b.y()) * 0.5);
        const double ux = dx / len;
        const double uy = dy / len;
        const double px = -uy;
        const double py = ux;

        QPainterPath chevron;
        chevron.moveTo(mid.x() - ux * 3.0 * s + px * 2.6 * s, mid.y() - uy * 3.0 * s + py * 2.6 * s);
        chevron.lineTo(mid.x() + ux * 2.5 * s, mid.y() + uy * 2.5 * s);
        chevron.lineTo(mid.x() - ux * 3.0 * s - px * 2.6 * s, mid.y() - uy * 3.0 * s - py * 2.6 * s);

        auto* arrow = scene_->addPath(chevron, QPen(QColor(255, 255, 255, 240), 1.8 * s,
                                                    Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        arrow->setZValue(5.5);
        pathItems_.append(arrow);
    }
}

void MapView::showSinglePath(const ts::ArrayList<ts::NodeId>& path) {
    drawRouteRibbon(path, QColor(22, 119, 255), QColor(22, 119, 255, 85));
}

void MapView::showRoundTripPath(const ts::ArrayList<ts::NodeId>& path) {
    drawRouteRibbon(path, QColor(124, 58, 237), QColor(124, 58, 237, 85));
}

void MapView::setStart(ts::NodeId node) {
    start_ = node;
    drawSelection();
}

void MapView::setTargets(const ts::ArrayList<ts::NodeId>& targets) {
    targets_ = targets;
    drawSelection();
}

void MapView::updateCongestion(double clockSeconds) {
    clock_ = clockSeconds;
    if (vectorLayer_ != nullptr) {
        // 矢量底图：道路颜色由 RoadColorFn 在绘制时按 clock_ 实时求解，
        // 只需触发一次重绘，不需要逐条改 QGraphicsLineItem。
        vectorLayer_->update();
        return;
    }
    const ts::DirectedGraph& g = service_->graph();
    const int n = std::min<int>(g.edgeCount(), static_cast<int>(roadItems_.size()));
    for (int e = 0; e < n; ++e) {
        if (auto* line = qgraphicsitem_cast<QGraphicsLineItem*>(roadItems_.at(e))) {
            QPen pen = line->pen();
            pen.setColor(roadColor(g.congestion(e, clock_)));
            line->setPen(pen);
        }
    }
}

void MapView::setFacilityLabelsVisible(bool visible) {
    if (showFacilityLabels_ == visible) return;
    showFacilityLabels_ = visible;
    if (vectorLayer_ != nullptr) vectorLayer_->setFacilityLabelsVisible(visible);
    redrawGraphOverlay();
}

void MapView::fitAll() {
    if (scene_ == nullptr || mapBounds_.isEmpty()) return;
    if (viewport()->width() < 50 || viewport()->height() < 50) return;
    resetTransform();
    fitInView(mapBounds_, Qt::KeepAspectRatioByExpanding);
    centerOn(hasFocusPos_ ? focusScenePos_ : mapBounds_.center());
    userZoomed_ = false;
}

void MapView::zoomIn() {
    userZoomed_ = true;
    scale(1.22, 1.22);
    refreshVectorTiles();
    refreshRasterTiles();
    refreshPoiLabelTiles();
    refreshZoomDependentOverlays();
}

void MapView::zoomOut() {
    userZoomed_ = true;
    scale(1.0 / 1.22, 1.0 / 1.22);
    refreshVectorTiles();
    refreshRasterTiles();
    refreshPoiLabelTiles();
    refreshZoomDependentOverlays();
}

void MapView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    if (!userZoomed_) {
        fitAll();
    }
    refreshVectorTiles();
    refreshPoiLabelTiles();
    refreshZoomDependentOverlays();
    repositionFacilityCard();
}

void MapView::showEvent(QShowEvent* event) {
    QGraphicsView::showEvent(event);
    if (!userZoomed_) {
        fitAll();
    }
    refreshVectorTiles();
    refreshPoiLabelTiles();
    refreshZoomDependentOverlays();
}

void MapView::wheelEvent(QWheelEvent* event) {
    const double factor = event->angleDelta().y() > 0 ? 1.18 : 1.0 / 1.18;
    userZoomed_ = true;
    scale(factor, factor);
    // 关键：缩放后立刻由当前变换推导所需 zoom 层级并换片，
    // 而不是让已有位图被双线性插值拉伸。
    refreshVectorTiles();
    refreshRasterTiles();
    refreshPoiLabelTiles();
    refreshZoomDependentOverlays();
    event->accept();
}

void MapView::updateViewportCursor() {
    if (panning_) {
        viewport()->setCursor(Qt::ClosedHandCursor);
    } else if (pickMode_ != 0) {
        viewport()->setCursor(Qt::CrossCursor);
    } else {
        viewport()->setCursor(Qt::OpenHandCursor);
    }
}

void MapView::setPickMode(int mode) {
    pickMode_ = mode;
    updateViewportCursor();
}

int MapView::hitTestFacility(const QPoint& viewportPos) const {
    if (service_ == nullptr || scene_ == nullptr || layerMode_ != MapLayerMode::Amap2D) {
        return ts::kInvalidNode;
    }
    // 使用 QGraphicsView::items(viewportPos) 能精确命中启用了 ItemIgnoresTransformations 的图标
    const QList<QGraphicsItem*> hits = items(viewportPos);
    for (QGraphicsItem* item : hits) {
        const QVariant v = item->data(kFacilityRole);
        if (v.isValid()) return v.toInt();
    }
    // 适当放宽点击热区（14px 屏幕半径），确保高德平面图设施图标好点不费力
    const QPointF scenePos = mapToScene(viewportPos);
    const double maxDist = pxToScene(14.0);
    double bestDist = maxDist;
    int bestNode = ts::kInvalidNode;
    const ts::DirectedGraph& g = service_->graph();
    for (QGraphicsItem* item : facilityItems_) {
        const QVariant v = item->data(kFacilityRole);
        if (!v.isValid()) continue;
        const int nid = v.toInt();
        if (nid < 0 || nid >= g.nodeCount()) continue;
        const QPointF np = mapPoint(g.node(nid).x, g.node(nid).y);
        const double d = std::hypot(np.x() - scenePos.x(), np.y() - scenePos.y());
        if (d < bestDist) {
            bestDist = d;
            bestNode = nid;
        }
    }
    return bestNode;
}

int MapView::hitTestNode(const QPoint& viewportPos) const {
    if (service_ == nullptr || scene_ == nullptr) return ts::kInvalidNode;
    const QList<QGraphicsItem*> hits = items(viewportPos);
    for (QGraphicsItem* item : hits) {
        const QVariant v = item->data(kNodeRole);
        if (v.isValid()) return v.toInt();
    }
    const QPointF scenePos = mapToScene(viewportPos);
    const ts::DirectedGraph& g = service_->graph();
    // 拾取模式下放宽吸附半径，按当前屏幕像素换算，避免缩放后吸附半径失真
    double bestDist = pxToScene(pickMode_ != 0 ? 48.0 : 24.0);
    int bestNode = ts::kInvalidNode;
    for (int i = 0; i < g.nodeCount(); ++i) {
        const QPointF np = mapPoint(g.node(i).x, g.node(i).y);
        const double d = std::hypot(np.x() - scenePos.x(), np.y() - scenePos.y());
        if (d < bestDist) {
            bestDist = d;
            bestNode = i;
        }
    }
    return bestNode;
}

void MapView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && facilityCard_ != nullptr && facilityCard_->isVisible()) {
        hideFacilityDetail();
        event->accept();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}

void MapView::mousePressEvent(QMouseEvent* event) {
    // 左键/中键按下：只记录起点，先不判定「点了哪个点」，避免拖动时误选
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        pressPos_ = event->pos();
        lastPanPos_ = event->pos();
        panning_ = false;
        leftPressed_ = (event->button() == Qt::LeftButton);
        pressedFacility_ = leftPressed_ ? hitTestFacility(event->pos()) : ts::kInvalidNode;
        pressedNode_ = leftPressed_ ? hitTestNode(event->pos()) : ts::kInvalidNode;
        updateViewportCursor();
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

void MapView::mouseMoveEvent(QMouseEvent* event) {
    if ((event->buttons() & (Qt::LeftButton | Qt::MiddleButton)) == 0) {
        QGraphicsView::mouseMoveEvent(event);
        return;
    }
    if (!panning_) {
        // 超过 6px 抖动才算拖动，小于阈值仍视为点击
        if ((event->pos() - pressPos_).manhattanLength() < 6) {
            event->accept();
            return;
        }
        panning_ = true;
        updateViewportCursor();
    }
    const QPoint delta = event->pos() - lastPanPos_;
    lastPanPos_ = event->pos();
    // 卫星模式下若拖动逼近当前 sceneRect 边缘，动态向外扩展可平移区域，避免放大后拖到边界卡死
    if (layerMode_ == MapLayerMode::AmapSatellite && scene_ != nullptr) {
        const QRectF vis = mapToScene(viewport()->rect()).boundingRect();
        const QRectF sr = scene_->sceneRect();
        const double marginX = std::max(vis.width(), 200.0);
        const double marginY = std::max(vis.height(), 200.0);
        if (vis.left() - sr.left() < marginX || sr.right() - vis.right() < marginX ||
            vis.top() - sr.top() < marginY || sr.bottom() - vis.bottom() < marginY) {
            const QPointF center = mapToScene(viewport()->rect().center());
            scene_->setSceneRect(sr.united(vis.adjusted(-marginX * 2.0, -marginY * 2.0,
                                                        marginX * 2.0, marginY * 2.0)));
            centerOn(center);
        }
    }
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
    event->accept();
}

void MapView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        // 只有「按下和抬起都在同一个点附近、且期间没平移」才算一次选点
        const bool isClick = leftPressed_ && !panning_ &&
                             (event->pos() - pressPos_).manhattanLength() < 6;
        if (isClick && !(event->modifiers() & Qt::ShiftModifier)) {
            // 高德平面图普通模式下，点击基础设施图标弹出详细信息卡片，不误触发追加途经点；
            // 处于起终点拾取模式（pickMode_ != 0）时，直接透传给导航选点逻辑。
            if (layerMode_ == MapLayerMode::Amap2D && pickMode_ == 0 && pressedFacility_ >= 0) {
                showFacilityDetail(pressedFacility_);
            } else {
                if (facilityCard_ != nullptr && facilityCard_->isVisible()) {
                    hideFacilityDetail();
                }
                if (pressedNode_ >= 0) {
                    emit nodeClicked(pressedNode_);
                }
            }
        }
        const bool wasPanning = panning_;
        panning_ = false;
        pressedNode_ = ts::kInvalidNode;
        pressedFacility_ = ts::kInvalidNode;
        leftPressed_ = false;
        updateViewportCursor();
        if (wasPanning) {
            refreshVectorTiles();
            refreshRasterTiles();
            refreshPoiLabelTiles();
        }
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}
