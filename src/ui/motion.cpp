// src/ui/motion.cpp
// 统一动效层实现。约束见 motion.h 顶部注释：200–320ms、ease-out / ease-in-out、
// 动画期间界面已处于最终状态（覆盖层对鼠标透明），可整体关闭。
#include "motion.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsOpacityEffect>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVariantAnimation>
#include <QtGlobal>

#include "app_settings.h"
#include "app_theme.h"
#include "theme.h"

namespace travel::ui::motion {

namespace {

bool g_enabled = true;

QElapsedTimer& clock() {
    static QElapsedTimer timer;
    if (!timer.isValid()) timer.start();
    return timer;
}

QColor mix(const QColor& a, const QColor& b, qreal t) {
    t = qBound<qreal>(0.0, t, 1.0);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

// 控件当前是否「真的在屏幕上」：不在屏幕上的控件做动画没有意义，直接落到最终状态
bool onScreen(const QWidget* w) {
    return w != nullptr && w->isVisible() && w->window() != nullptr &&
           w->window()->isVisible() && !w->window()->isMinimized();
}

// ===========================================================================
// 页面切换覆盖层
//
// 做法：切换前把「旧画面」截成图，盖在 QStackedWidget 上；立刻切到新页，
// 下一轮事件循环（新页布局已完成）再截「新画面」，在覆盖层里让新画面
// 从 12px 下方 / 侧方淡入、浮到原位，结束后删掉覆盖层。
//
// 为什么不直接给真实页面加 QGraphicsOpacityEffect：
//   ① 页面里大量卡片已经挂着投影 effect，嵌套 effect 每帧都要离屏重绘整页，地图页会掉帧；
//   ② 覆盖层对鼠标透明，真实页面从第一毫秒起就处在最终位置、可以点击——功能优先。
// 截图用 window()->grab(区域)：拿到的是「页面 + 它背后的画布」合成后的不透明画面，
// 透明页面也不会在过渡中透出底下的真实控件（否则会出现半透明重影）。
// ===========================================================================
class StackOverlay : public QWidget {
public:
    StackOverlay(QWidget* stack, const QPixmap& from, Axis axis, int direction)
        : QWidget(stack), from_(from), axis_(axis), direction_(direction) {
        setObjectName(QStringLiteral("motion_stack_overlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setGeometry(stack->rect());
        stack->installEventFilter(this);
    }

    void setTo(const QPixmap& to) {
        to_ = to;
        update();
    }

    void setProgress(qreal t) {
        t_ = t;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (!from_.isNull()) {
            p.drawPixmap(0, 0, from_);
        } else {
            p.fillRect(rect(), palette().window());
        }
        if (to_.isNull()) return;

        // 位移随进度收敛到 0；透明度用同一进度，二者共用一条 ease-out 曲线
        const qreal rest = 1.0 - t_;
        QPointF offset(0.0, 0.0);
        if (axis_ == Axis::Vertical) {
            offset.setY(12.0 * rest);
        } else if (axis_ == Axis::Horizontal) {
            offset.setX(24.0 * rest * direction_);
        }
        p.setOpacity(t_);
        p.drawPixmap(offset, to_);
    }

    bool eventFilter(QObject* obj, QEvent* event) override {
        // 过渡途中窗口尺寸变了：快照已经对不上，直接结束过渡，露出真实页面
        if (obj == parent() && event->type() == QEvent::Resize) {
            hide();
            deleteLater();
        }
        return QWidget::eventFilter(obj, event);
    }

private:
    QPixmap from_;
    QPixmap to_;
    Axis axis_;
    int direction_ = 1;
    qreal t_ = 0.0;
};

QPixmap grabStackArea(QWidget* stack) {
    QWidget* win = stack->window();
    if (win == nullptr) return stack->grab();
    const QPoint topLeft = stack->mapTo(win, QPoint(0, 0));
    return win->grab(QRect(topLeft, stack->size()));
}

// ===========================================================================
// 悬浮抬升：按钮 / 卡片的投影随 hover / 按下平滑变化
// ===========================================================================
constexpr const char* kLiftAnim = "motion_lift_anim";
constexpr const char* kOwnLiftFx = "motion_lift_fx";

QColor roleShadowColor(const QWidget* w, int* maxAlpha) {
    const QString role = w->property("role").toString();
    *maxAlpha = 70;
    if (role == QLatin1String("secondary")) {
        *maxAlpha = 34;
        return QColor(16, 32, 64);
    }
    if (role == QLatin1String("accent")) return QColor(14, 159, 110);
    if (role == QLatin1String("purple")) return QColor(124, 58, 237);
    if (role == QLatin1String("danger")) return QColor(220, 38, 38);
    // 自定义样式的按钮（无 role）用中性投影，不擅自染成品牌色
    if (role.isEmpty() && !w->styleSheet().isEmpty()) {
        *maxAlpha = 38;
        return QColor(16, 32, 64);
    }
    return QColor(42, 91, 247);
}

bool hasTransparentBackground(const QWidget* w) {
    QString ss = w->styleSheet();
    if (ss.isEmpty()) return false;
    ss.remove(QLatin1Char(' '));
    ss = ss.toLower();
    return ss.contains(QLatin1String("background:transparent")) ||
           ss.contains(QLatin1String("background-color:transparent")) ||
           ss.contains(QLatin1String("background:none"));
}

bool wantsLift(QWidget* w) {
    if (w->property("noMotion").toBool() || w->property("motion_revealing").toBool()) {
        return false;
    }
    QGraphicsEffect* eff = w->graphicsEffect();
    if (w->property("hoverLift").toBool()) {
        return qobject_cast<QGraphicsDropShadowEffect*>(eff) != nullptr;
    }
    auto* btn = qobject_cast<QPushButton*>(w);
    if (btn == nullptr) return false;
    if (btn->isFlat() || btn->property("nav").toBool()) return false;
    if (btn->property("role").toString() == QLatin1String("ghost")) return false;
    if (eff != nullptr && qobject_cast<QGraphicsDropShadowEffect*>(eff) == nullptr) return false;
    // 透明底按钮的投影会落在文字笔画上，糊成一圈灰雾，宁可不做
    if (eff == nullptr && hasTransparentBackground(btn)) return false;
    return true;
}

void applyLift(QWidget* w, qreal level) {
    auto* fx = qobject_cast<QGraphicsDropShadowEffect*>(w->graphicsEffect());
    if (fx == nullptr) return;
    w->setProperty("motion_level", level);
    if (fx->objectName() == QLatin1String(kOwnLiftFx)) {
        int maxAlpha = 70;
        QColor c = roleShadowColor(w, &maxAlpha);
        c.setAlpha(static_cast<int>(maxAlpha * level));
        fx->setColor(c);
        fx->setBlurRadius(6.0 + 12.0 * level);
        fx->setOffset(0.0, 1.0 + 3.0 * level);
        return;
    }
    // 卡片原本就有投影：在原参数上「再浮起一点」，离开时回到原样
    if (!fx->property("base_set").toBool()) {
        fx->setProperty("base_set", true);
        fx->setProperty("base_blur", fx->blurRadius());
        fx->setProperty("base_dy", fx->offset().y());
        fx->setProperty("base_alpha", fx->color().alpha());
    }
    const qreal blur = fx->property("base_blur").toReal();
    const qreal dy = fx->property("base_dy").toReal();
    const int alpha = fx->property("base_alpha").toInt();
    QColor c = fx->color();
    c.setAlpha(qBound(0, static_cast<int>(alpha + 16 * level), 255));
    fx->setColor(c);
    fx->setBlurRadius(blur + 12.0 * level);
    fx->setOffset(0.0, dy + 4.0 * level);
}

void dropOwnLift(QWidget* w) {
    if (auto* anim = w->findChild<QVariantAnimation*>(QLatin1String(kLiftAnim),
                                                      Qt::FindDirectChildrenOnly)) {
        anim->stop();
    }
    QGraphicsEffect* fx = w->graphicsEffect();
    if (fx != nullptr && fx->objectName() == QLatin1String(kOwnLiftFx)) {
        w->setGraphicsEffect(nullptr);  // 用完即删：静止的按钮不背 effect 的离屏绘制开销
    } else {
        applyLift(w, 0.0);
    }
    w->setProperty("motion_level", 0.0);
}

void liftTo(QWidget* w, qreal target) {
    if (w->graphicsEffect() == nullptr) {
        if (target <= 0.0) return;
        auto* fx = new QGraphicsDropShadowEffect(w);
        fx->setObjectName(QLatin1String(kOwnLiftFx));
        fx->setBlurRadius(0.0);
        fx->setOffset(0.0, 0.0);
        fx->setColor(QColor(0, 0, 0, 0));
        w->setGraphicsEffect(fx);
    }

    auto* anim = w->findChild<QVariantAnimation*>(QLatin1String(kLiftAnim),
                                                  Qt::FindDirectChildrenOnly);
    if (anim == nullptr) {
        anim = new QVariantAnimation(w);
        anim->setObjectName(QLatin1String(kLiftAnim));
        anim->setDuration(kFast);
        anim->setEasingCurve(easeOut());
        QObject::connect(anim, &QVariantAnimation::valueChanged, w,
                         [w](const QVariant& v) { applyLift(w, v.toReal()); });
        QObject::connect(anim, &QVariantAnimation::finished, w, [w, anim]() {
            if (anim->endValue().toReal() <= 0.0) dropOwnLift(w);
        });
    }
    anim->stop();
    anim->setStartValue(w->property("motion_level").toReal());
    anim->setEndValue(target);
    anim->start();
}

void handleLift(QWidget* w, QEvent* e) {
    switch (e->type()) {
        case QEvent::Enter:
            if (w->isEnabled()) liftTo(w, 1.0);
            break;
        case QEvent::Leave:
            liftTo(w, 0.0);
            break;
        case QEvent::MouseButtonPress:
            if (static_cast<QMouseEvent*>(e)->button() == Qt::LeftButton) liftTo(w, 0.35);
            break;
        case QEvent::MouseButtonRelease: {
            const auto* me = static_cast<QMouseEvent*>(e);
            liftTo(w, w->rect().contains(me->position().toPoint()) ? 1.0 : 0.0);
            break;
        }
        case QEvent::Hide:
            dropOwnLift(w);
            break;
        case QEvent::EnabledChange:
            if (!w->isEnabled()) dropOwnLift(w);
            break;
        default:
            break;
    }
}

// ===========================================================================
// 列表：数据从空到有 / 整体重置时视口淡入
// ===========================================================================
void scheduleViewFade(QAbstractItemView* view) {
    if (view->property("motion_fade_pending").toBool()) return;
    view->setProperty("motion_fade_pending", true);
    QPointer<QAbstractItemView> guard(view);
    // 推迟一轮：clear() + 逐行插入通常在同一段代码里完成，合并成一次淡入
    QTimer::singleShot(0, view, [guard]() {
        if (guard.isNull()) return;
        guard->setProperty("motion_fade_pending", false);
        if (guard->model() == nullptr || guard->model()->rowCount() == 0) return;
        if (!onScreen(guard)) return;
        // 限频：连续刷新（如逐字联想）只在第一次淡入，避免列表反复闪
        const qint64 now = clock().elapsed();
        const qint64 last = guard->property("motion_last_fade").toLongLong();
        if (last > 0 && now - last < 900) return;
        guard->setProperty("motion_last_fade", now);
        fadeInView(guard);
    });
}

void hookView(QAbstractItemView* view) {
    if (view->property("motion_hooked").toBool()) return;
    view->setProperty("motion_hooked", true);
    if (view->window() != nullptr && view->window()->windowType() == Qt::Popup) return;
    QAbstractItemModel* model = view->model();
    if (model == nullptr) return;
    QObject::connect(model, &QAbstractItemModel::modelReset, view, [view]() {
        if (!view->property("noMotion").toBool()) scheduleViewFade(view);
    });
    QObject::connect(model, &QAbstractItemModel::rowsInserted, view,
                     [view, model](const QModelIndex& parent, int first, int last) {
                         if (view->property("noMotion").toBool()) return;
                         if (!parent.isValid() && first == 0 && model->rowCount() == last + 1) {
                             scheduleViewFade(view);
                         }
                     });
}

// ===========================================================================
// 标签页：在 QTabBar 处理按下之前截下旧画面，交给 switchStack 做过渡。
// 只拦鼠标点击；程序化 setCurrentIndex 不加动画，保持脚本 / 演示的确定性。
// ===========================================================================
void onTabPress(QTabBar* bar, QMouseEvent* me) {
    if (me->button() != Qt::LeftButton) return;
    auto* tabs = qobject_cast<QTabWidget*>(bar->parentWidget());
    if (tabs == nullptr || tabs->property("noMotion").toBool()) return;
    const int index = bar->tabAt(me->position().toPoint());
    if (index < 0 || index == tabs->currentIndex() || !bar->isTabEnabled(index)) return;
    auto* stack = tabs->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly);
    if (stack != nullptr) switchStack(stack, index, Axis::Horizontal);
}

// ===========================================================================
// 全局导演：一个应用级事件过滤器，按事件类型分发。
// 先按 type 过滤再做 qobject_cast，绝大多数事件第一步就返回，开销可以忽略。
// ===========================================================================
class Director : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        const QEvent::Type type = event->type();
        switch (type) {
            case QEvent::Show:
            case QEvent::Enter:
            case QEvent::Leave:
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::Hide:
            case QEvent::EnabledChange:
                break;
            default:
                return false;
        }
        if (!obj->isWidgetType()) return false;
        auto* w = static_cast<QWidget*>(obj);

        if (type == QEvent::Show) {
            onShow(w);
            return false;
        }
        if (!g_enabled) {
            // 关掉动效后仍要把残留的投影收掉
            if (type == QEvent::Leave || type == QEvent::Hide) {
                if (w->graphicsEffect() != nullptr &&
                    w->graphicsEffect()->objectName() == QLatin1String(kOwnLiftFx)) {
                    dropOwnLift(w);
                }
            }
            return false;
        }
        if (type == QEvent::MouseButtonPress) {
            if (auto* bar = qobject_cast<QTabBar*>(w)) {
                onTabPress(bar, static_cast<QMouseEvent*>(event));
                return false;
            }
        }
        if (wantsLift(w)) handleLift(w, event);
        return false;
    }

private:
    static void onShow(QWidget* w) {
        if (auto* view = qobject_cast<QAbstractItemView*>(w)) {
            hookView(view);
            return;
        }
        if (!g_enabled || !w->isWindow()) return;
        auto* dialog = qobject_cast<QDialog*>(w);
        if (dialog == nullptr || dialog->property("noMotion").toBool()) return;
        const Qt::WindowType wt = dialog->windowType();
        if (wt == Qt::Popup || wt == Qt::ToolTip || wt == Qt::SplashScreen) return;
        // Show 事件先于原生窗口上屏发出：此刻置 0 不会闪出一帧不透明的窗口
        dialog->setWindowOpacity(0.0);
        auto* anim = new QPropertyAnimation(dialog, "windowOpacity", dialog);
        anim->setDuration(kBase);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->setEasingCurve(easeOut());
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
};

}  // namespace

// ===========================================================================
// 全局开关
// ===========================================================================
bool enabled() { return g_enabled; }

void setEnabled(bool on) { g_enabled = on; }

void install(QApplication* app) {
    if (app == nullptr) return;
    clock();
    g_enabled = AppSettings::motionEnabled() && !qEnvironmentVariableIsSet("TRAVEL_REDUCED_MOTION");
    auto* director = new Director(app);
    app->installEventFilter(director);
}

// ===========================================================================
// 页面切换
// ===========================================================================
void switchStack(QStackedWidget* stack, int index, Axis axis) {
    if (stack == nullptr || index < 0 || index >= stack->count()) return;
    const int from = stack->currentIndex();
    if (index == from) return;
    if (!g_enabled || !onScreen(stack) || stack->width() <= 0 || stack->height() <= 0) {
        stack->setCurrentIndex(index);
        return;
    }

    // 旧画面：若上一段过渡还在播，截到的就是它此刻的中间帧，衔接不会跳
    const QPixmap fromPix = grabStackArea(stack);
    const auto running = stack->findChildren<QWidget*>(QStringLiteral("motion_stack_overlay"),
                                                       Qt::FindDirectChildrenOnly);
    for (QWidget* old : running) {
        old->hide();
        old->deleteLater();
    }

    auto* overlay = new StackOverlay(stack, fromPix, axis, index > from ? 1 : -1);
    overlay->show();
    overlay->raise();
    stack->setCurrentIndex(index);

    QPointer<StackOverlay> guard(overlay);
    QPointer<QStackedWidget> stackGuard(stack);
    // 新页可能是刚懒创建的：等一轮事件循环让布局落定，再截「新画面」
    QTimer::singleShot(0, overlay, [guard, stackGuard]() {
        if (guard.isNull() || stackGuard.isNull()) return;
        // 截图时先把覆盖层藏起来；hide/show 在同一轮事件里完成，屏幕上不会闪
        guard->hide();
        const QPixmap toPix = grabStackArea(stackGuard);
        guard->show();
        guard->raise();
        guard->setTo(toPix);

        auto* anim = new QVariantAnimation(guard);
        anim->setDuration(kBase);
        anim->setStartValue(0.0);
        anim->setEndValue(1.0);
        anim->setEasingCurve(easeOut());
        StackOverlay* raw = guard.data();
        QObject::connect(anim, &QVariantAnimation::valueChanged, raw,
                         [raw](const QVariant& v) { raw->setProgress(v.toReal()); });
        QObject::connect(anim, &QVariantAnimation::finished, raw, [raw]() {
            raw->hide();
            raw->deleteLater();
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    });
}

void switchStack(QStackedWidget* stack, QWidget* page, Axis axis) {
    if (stack == nullptr || page == nullptr) return;
    switchStack(stack, stack->indexOf(page), axis);
}

// ===========================================================================
// 面板展开 / 收起
// ===========================================================================
void setExpanded(QWidget* panel, bool expanded) {
    if (panel == nullptr) return;
    constexpr const char* kExpandAnim = "motion_expand_anim";
    constexpr const char* kExpandFx = "motion_expand_fx";

    auto* running = panel->findChild<QVariantAnimation*>(QLatin1String(kExpandAnim),
                                                         Qt::FindDirectChildrenOnly);
    // 原始约束：若上一段动画还没播完，以它记下的为准（此刻的 min/max 是动画中间值）
    int origMin = panel->minimumHeight();
    int origMax = panel->maximumHeight();
    if (running != nullptr) {
        origMin = running->property("origMin").toInt();
        origMax = running->property("origMax").toInt();
        running->stop();
        running->setObjectName(QString());  // 让下一次 findChild 找到的是新动画，而不是待删的旧动画
        running->deleteLater();
    }
    auto* fx = qobject_cast<QGraphicsOpacityEffect*>(panel->graphicsEffect());
    const bool ownFx = fx != nullptr && fx->objectName() == QLatin1String(kExpandFx);

    auto finish = [panel, origMin, origMax, expanded]() {
        panel->setMinimumHeight(origMin);
        panel->setMaximumHeight(origMax);
        QGraphicsEffect* eff = panel->graphicsEffect();
        if (eff != nullptr && eff->objectName() == QLatin1String(kExpandFx)) {
            panel->setGraphicsEffect(nullptr);
        }
        panel->setVisible(expanded);
    };

    QWidget* parent = panel->parentWidget();
    const bool shownNow = !panel->isHidden() && running == nullptr;
    if (!g_enabled || parent == nullptr || !onScreen(parent) || (expanded && shownNow) ||
        (!expanded && panel->isHidden())) {
        finish();
        return;
    }

    // 目标高度：先还原约束再量 sizeHint；固定高度（min == max）的控件直接用那个值
    panel->setMinimumHeight(origMin);
    panel->setMaximumHeight(origMax);
    int target = 0;
    if (expanded) {
        if (origMin == origMax) {
            target = origMin;
        } else {
            int width = panel->width();
            if (panel->isHidden() || width <= 0) width = parent->contentsRect().width();
            target = panel->hasHeightForWidth() ? panel->heightForWidth(width)
                                                : panel->sizeHint().height();
            target = qBound(origMin, target, origMax);
        }
    }
    const int startH = panel->isHidden() ? 0 : panel->height();

    panel->setMinimumHeight(0);
    panel->setMaximumHeight(startH);
    if (expanded) panel->setVisible(true);

    if (!ownFx && panel->graphicsEffect() == nullptr) {
        fx = new QGraphicsOpacityEffect(panel);
        fx->setObjectName(QLatin1String(kExpandFx));
        fx->setOpacity(expanded ? 0.0 : 1.0);
        panel->setGraphicsEffect(fx);
    } else if (!ownFx) {
        fx = nullptr;  // 面板自带别的 effect：只做高度动画，不抢它的 effect
    }
    const qreal startOpacity = fx != nullptr ? fx->opacity() : 1.0;
    const qreal endOpacity = expanded ? 1.0 : 0.0;

    auto* anim = new QVariantAnimation(panel);
    anim->setObjectName(QLatin1String(kExpandAnim));
    anim->setProperty("origMin", origMin);
    anim->setProperty("origMax", origMax);
    anim->setDuration(kSlow);
    anim->setEasingCurve(easeInOut());
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    QPointer<QGraphicsOpacityEffect> fxGuard(fx);
    QObject::connect(anim, &QVariantAnimation::valueChanged, panel,
                     [panel, startH, target, startOpacity, endOpacity, fxGuard](const QVariant& v) {
                         const qreal t = v.toReal();
                         panel->setMaximumHeight(
                             static_cast<int>(startH + (target - startH) * t + 0.5));
                         if (!fxGuard.isNull()) {
                             fxGuard->setOpacity(startOpacity + (endOpacity - startOpacity) * t);
                         }
                     });
    QObject::connect(anim, &QVariantAnimation::finished, panel, [anim, finish]() {
        anim->setObjectName(QString());
        finish();
        anim->deleteLater();
    });
    anim->start();
}

// ===========================================================================
// 弹窗淡出
// ===========================================================================
void closeDialog(QDialog* dialog, int result) {
    if (dialog == nullptr) return;
    if (!g_enabled || !dialog->isWindow() || !dialog->isVisible()) {
        dialog->done(result);
        return;
    }
    if (dialog->property("motion_closing").toBool()) return;
    dialog->setProperty("motion_closing", true);
    QPointer<QDialog> guard(dialog);
    auto* anim = new QPropertyAnimation(dialog, "windowOpacity", dialog);
    anim->setDuration(kFast);
    anim->setStartValue(dialog->windowOpacity());
    anim->setEndValue(0.0);
    anim->setEasingCurve(easeInOut());
    QObject::connect(anim, &QPropertyAnimation::finished, dialog, [guard, result]() {
        if (guard.isNull()) return;
        guard->done(result);
        guard->setWindowOpacity(1.0);  // 弹窗可能被复用：下次打开要是完整不透明
        guard->setProperty("motion_closing", false);
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

// ===========================================================================
// 卡片 / 列表载入
// ===========================================================================
void fadeIn(QWidget* w, int delayMs) {
    if (w == nullptr || !g_enabled || w->property("motion_revealing").toBool()) return;

    // 已有投影：先记下参数（若正处于悬浮抬升，取它的静止值）
    QGraphicsEffect* eff = w->graphicsEffect();
    bool hadShadow = false;
    qreal blur = 0.0;
    QPointF offset;
    QColor color;
    if (auto* shadow = qobject_cast<QGraphicsDropShadowEffect*>(eff)) {
        if (shadow->objectName() != QLatin1String(kOwnLiftFx)) {
            hadShadow = true;
            const bool based = shadow->property("base_set").toBool();
            blur = based ? shadow->property("base_blur").toReal() : shadow->blurRadius();
            offset = QPointF(shadow->offset().x(),
                             based ? shadow->property("base_dy").toReal() : shadow->offset().y());
            color = shadow->color();
            if (based) color.setAlpha(shadow->property("base_alpha").toInt());
        }
    } else if (eff != nullptr) {
        return;  // 未知 effect：不碰
    }

    w->setProperty("motion_revealing", true);
    w->setProperty("motion_level", 0.0);
    auto* op = new QGraphicsOpacityEffect(w);
    op->setOpacity(0.0);
    w->setGraphicsEffect(op);  // 会删除旧投影，结束时按记下的参数补回

    auto* anim = new QVariantAnimation(w);
    anim->setDuration(kBase);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setEasingCurve(easeOut());
    QPointer<QGraphicsOpacityEffect> opGuard(op);
    QObject::connect(anim, &QVariantAnimation::valueChanged, w, [opGuard](const QVariant& v) {
        if (!opGuard.isNull()) opGuard->setOpacity(v.toReal());
    });
    QObject::connect(anim, &QVariantAnimation::finished, w,
                     [w, hadShadow, blur, offset, color]() {
                         w->setProperty("motion_revealing", false);
                         if (!hadShadow) {
                             w->setGraphicsEffect(nullptr);
                             return;
                         }
                         // 内容到位后再让投影 200ms 渐显，卡片像是「落」到纸面上
                         auto* shadow = new QGraphicsDropShadowEffect(w);
                         shadow->setBlurRadius(blur);
                         shadow->setOffset(offset);
                         QColor start = color;
                         start.setAlpha(0);
                         shadow->setColor(start);
                         w->setGraphicsEffect(shadow);
                         auto* shadowAnim = new QVariantAnimation(shadow);
                         shadowAnim->setDuration(kFast);
                         shadowAnim->setStartValue(0);
                         shadowAnim->setEndValue(color.alpha());
                         shadowAnim->setEasingCurve(easeOut());
                         QObject::connect(shadowAnim, &QVariantAnimation::valueChanged, shadow,
                                          [shadow, color](const QVariant& v) {
                                              QColor c = color;
                                              c.setAlpha(v.toInt());
                                              shadow->setColor(c);
                                          });
                         shadowAnim->start(QAbstractAnimation::DeleteWhenStopped);
                     });
    QObject::connect(anim, &QVariantAnimation::finished, anim, &QObject::deleteLater);
    if (delayMs <= 0) {
        anim->start();
    } else {
        QTimer::singleShot(delayMs, anim, [anim]() { anim->start(); });
    }
}

void reveal(const QList<QWidget*>& items, int staggerMs) {
    if (!g_enabled) return;
    int delay = 0;
    for (QWidget* w : items) {
        fadeIn(w, delay);
        delay += staggerMs;
    }
}

void fadeInView(QAbstractItemView* view) {
    if (view == nullptr || !g_enabled) return;
    QWidget* vp = view->viewport();
    if (vp == nullptr) return;
    constexpr const char* kViewFx = "motion_view_fx";
    auto* fx = qobject_cast<QGraphicsOpacityEffect*>(vp->graphicsEffect());
    if (vp->graphicsEffect() != nullptr &&
        (fx == nullptr || fx->objectName() != QLatin1String(kViewFx))) {
        return;
    }
    if (fx == nullptr) {
        fx = new QGraphicsOpacityEffect(vp);
        fx->setObjectName(QLatin1String(kViewFx));
        vp->setGraphicsEffect(fx);
    }
    fx->setOpacity(0.0);
    auto* anim = new QVariantAnimation(fx);
    anim->setDuration(kBase);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setEasingCurve(easeOut());
    QPointer<QGraphicsOpacityEffect> fxGuard(fx);
    QObject::connect(anim, &QVariantAnimation::valueChanged, fx, [fxGuard](const QVariant& v) {
        if (!fxGuard.isNull()) fxGuard->setOpacity(v.toReal());
    });
    QPointer<QWidget> vpGuard(vp);
    QObject::connect(anim, &QVariantAnimation::finished, vp, [vpGuard, fxGuard]() {
        if (vpGuard.isNull() || fxGuard.isNull()) return;
        if (vpGuard->graphicsEffect() == fxGuard.data()) vpGuard->setGraphicsEffect(nullptr);
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

// ===========================================================================
// 侧栏选中指示条
// ===========================================================================
SlidingIndicator::SlidingIndicator(QWidget* host) : QWidget(host) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    hide();
    if (host != nullptr) host->installEventFilter(this);

    anim_ = new QVariantAnimation(this);
    anim_->setDuration(kBase);
    anim_->setEasingCurve(easeOut());
    connect(anim_, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& v) { setGeometry(v.toRect()); });
}

void SlidingIndicator::setTargets(const QList<QWidget*>& targets) {
    targets_.clear();
    for (QWidget* t : targets) {
        targets_.append(t);
        if (t != nullptr) t->installEventFilter(this);
    }
}

QRect SlidingIndicator::targetRect(int index) const {
    if (index < 0 || index >= targets_.size() || targets_[index].isNull()) return {};
    QWidget* t = targets_[index];
    QWidget* host = parentWidget();
    if (host == nullptr) return t->geometry();
    return QRect(t->mapTo(host, QPoint(0, 0)), t->size());
}

void SlidingIndicator::snap() {
    if (anim_->state() == QAbstractAnimation::Running) return;
    const QRect r = targetRect(current_);
    if (r.isValid()) {
        setGeometry(r);
        show();
        lower();
    }
}

void SlidingIndicator::setCurrent(int index, bool animate) {
    const QRect r = targetRect(index);
    const bool canAnimate = animate && g_enabled && current_ >= 0 && isVisible() &&
                            onScreen(parentWidget()) && r.isValid();
    current_ = index;
    if (!r.isValid()) {
        hide();
        return;
    }
    if (!canAnimate) {
        anim_->stop();
        setGeometry(r);
        show();
        lower();
        return;
    }
    anim_->stop();
    anim_->setStartValue(geometry());
    anim_->setEndValue(r);
    anim_->start();
}

bool SlidingIndicator::eventFilter(QObject* obj, QEvent* event) {
    switch (event->type()) {
        case QEvent::Resize:
        case QEvent::Move:
        case QEvent::LayoutRequest:
        case QEvent::Show:
            // 布局变化（窗口缩放、滚动条出现）时让指示条贴回目标，不做动画
            QTimer::singleShot(0, this, [this]() { snap(); });
            break;
        default:
            break;
    }
    return QWidget::eventFilter(obj, event);
}

void SlidingIndicator::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QLinearGradient g(r.topLeft(), r.topRight());
    g.setColorAt(0.0, QColor(58, 108, 255, 92));
    g.setColorAt(1.0, QColor(58, 108, 255, 16));
    QPainterPath path;
    path.addRoundedRect(r, 10.0, 10.0);
    p.fillPath(path, g);
    // 左侧品牌竖条：上下各收 9px，读起来是「标记」而不是边框
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(91, 140, 255));
    p.drawRoundedRect(QRectF(0.0, 9.0, 3.0, qMax<qreal>(0.0, r.height() - 18.0)), 1.5, 1.5);
}

// ===========================================================================
// 开关
// ===========================================================================
namespace {
constexpr int kTrackW = 36;
constexpr int kTrackH = 20;
constexpr int kKnobInset = 2;
constexpr int kTextGap = 10;
}  // namespace

ToggleSwitch::ToggleSwitch(const QString& text, QWidget* parent) : QCheckBox(text, parent) {
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);

    knobAnim_ = new QVariantAnimation(this);
    knobAnim_->setDuration(kFast);
    knobAnim_->setEasingCurve(easeOut());
    connect(knobAnim_, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& v) { setProgress(v.toReal()); });

    hoverAnim_ = new QVariantAnimation(this);
    hoverAnim_->setDuration(kFast);
    hoverAnim_->setEasingCurve(easeOut());
    connect(hoverAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        hover_ = v.toReal();
        update();
    });

    // 用户鼠标点击 / 键盘切换时 Qt 走 nextCheckState() -> toggled(bool)，不会调用 checkStateSet()；
    // 必须连接 toggled 信号，才能在点击时平滑驱动滑块与轨道颜色过渡。
    connect(this, &QCheckBox::toggled, this, &ToggleSwitch::animateTo);
}

void ToggleSwitch::setProgress(qreal p) {
    progress_ = qBound<qreal>(0.0, p, 1.0);
    update();
}

QSize ToggleSwitch::sizeHint() const {
    const QFontMetrics fm = fontMetrics();
    int w = kTrackW + 4;
    if (!text().isEmpty()) w += kTextGap + fm.horizontalAdvance(text());
    return {w, qMax(kTrackH + 6, fm.height() + 6)};
}

bool ToggleSwitch::hitButton(const QPoint& pos) const { return rect().contains(pos); }

void ToggleSwitch::checkStateSet() {
    QCheckBox::checkStateSet();
    animateTo(isChecked());
}

void ToggleSwitch::animateTo(bool checked) {
    const qreal target = checked ? 1.0 : 0.0;
    if (!g_enabled || !onScreen(this)) {
        knobAnim_->stop();
        setProgress(target);
        return;
    }
    if (knobAnim_->state() == QAbstractAnimation::Running &&
        qFuzzyCompare(knobAnim_->endValue().toReal() + 1.0, target + 1.0)) {
        return;
    }
    if (knobAnim_->state() != QAbstractAnimation::Running &&
        qFuzzyCompare(progress_ + 1.0, target + 1.0)) {
        return;
    }
    knobAnim_->stop();
    knobAnim_->setStartValue(progress_);
    knobAnim_->setEndValue(target);
    knobAnim_->start();
}

void ToggleSwitch::enterEvent(QEnterEvent* e) {
    QCheckBox::enterEvent(e);
    hoverAnim_->stop();
    hoverAnim_->setStartValue(hover_);
    hoverAnim_->setEndValue(1.0);
    hoverAnim_->start();
}

void ToggleSwitch::leaveEvent(QEvent* e) {
    QCheckBox::leaveEvent(e);
    hoverAnim_->stop();
    hoverAnim_->setStartValue(hover_);
    hoverAnim_->setEndValue(0.0);
    hoverAnim_->start();
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled()) p.setOpacity(0.5);

    const bool dark = ThemeManager::instance().isDark();
    const QColor offTrack = dark ? QColor(58, 74, 99) : QColor(201, 212, 229);
    const QColor onTrack = dark ? QColor(QString::fromUtf8(brand::kLift))
                                : QColor(QString::fromUtf8(brand::kMain));

    const qreal top = (height() - kTrackH) / 2.0;
    const QRectF track(2.0, top, kTrackW, kTrackH);

    // 悬停 / 键盘焦点：轨道外一圈很淡的品牌色光晕
    const bool keyboardFocus = hasFocus() && window() != nullptr &&
                               window()->testAttribute(Qt::WA_KeyboardFocusChange);
    const qreal halo = qMax(hover_ * 0.6, keyboardFocus ? 1.0 : 0.0);
    if (halo > 0.0) {
        QColor h = onTrack;
        h.setAlphaF(0.16 * halo);
        p.setPen(Qt::NoPen);
        p.setBrush(h);
        p.drawRoundedRect(track.adjusted(-2.5, -2.5, 2.5, 2.5), (kTrackH + 5) / 2.0,
                          (kTrackH + 5) / 2.0);
    }

    p.setPen(Qt::NoPen);
    p.setBrush(mix(offTrack, onTrack, progress_));
    p.drawRoundedRect(track, kTrackH / 2.0, kTrackH / 2.0);

    const qreal knobD = kTrackH - kKnobInset * 2;
    const qreal travel = kTrackW - kKnobInset * 2 - knobD;
    const QRectF knob(track.left() + kKnobInset + travel * progress_, track.top() + kKnobInset,
                      knobD, knobD);
    p.setBrush(QColor(8, 20, 40, 46));
    p.drawEllipse(knob.translated(0.0, 1.0));
    p.setBrush(QColor(255, 255, 255));
    p.drawEllipse(knob);

    if (!text().isEmpty()) {
        const QRect textRect(static_cast<int>(track.right()) + kTextGap, 0,
                             width() - static_cast<int>(track.right()) - kTextGap, height());
        p.setPen(palette().color(QPalette::WindowText));
        p.setFont(font());
        const QString elided =
            fontMetrics().elidedText(text(), Qt::ElideRight, textRect.width());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
    }
}

// ===========================================================================
// 轻提示（淡入淡出浮层 Toast）
// ===========================================================================
namespace {

class FloatingToast : public QWidget {
public:
    FloatingToast(QWidget* host, const QString& text, ToastTone tone, int holdMs)
        : QWidget(host), text_(text), tone_(tone), holdMs_(qMax(900, holdMs)) {
        setObjectName(QStringLiteral("motion_floating_toast"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_TranslucentBackground, true);

        QFont f = font();
        f.setPixelSize(13);
        f.setWeight(QFont::DemiBold);
        setFont(f);

        const QFontMetrics fm(f);
        const int maxTextW = qMax(220, host->width() - 120);
        const QRect br = fm.boundingRect(QRect(0, 0, maxTextW, 120), Qt::TextWordWrap, text_);
        const int pillW = qMin(maxTextW + 54, br.width() + 54);
        const int pillH = qMax(40, br.height() + 20);
        // 四周留出阴影边距
        resize(pillW + 24, pillH + 24);

        host->installEventFilter(this);
        reposition();
        show();
        raise();

        if (!enabled() || !onScreen(host)) {
            opacity_ = 1.0;
            offsetY_ = 0.0;
            update();
            QTimer::singleShot(holdMs_, this, &QObject::deleteLater);
            return;
        }

        // 1) 淡入 + 轻盈滑落到位（260ms OutCubic）
        auto* enterAnim = new QVariantAnimation(this);
        enterAnim->setDuration(kBase);
        enterAnim->setEasingCurve(easeOut());
        enterAnim->setStartValue(0.0);
        enterAnim->setEndValue(1.0);
        connect(enterAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            const qreal t = v.toReal();
            opacity_ = t;
            offsetY_ = -12.0 * (1.0 - t);
            update();
        });
        connect(enterAnim, &QVariantAnimation::finished, this, [this]() {
            opacity_ = 1.0;
            offsetY_ = 0.0;
            update();
            // 2) 停留后平滑淡出并微幅上浮（260ms InOutCubic）
            QTimer::singleShot(holdMs_, this, [this]() {
                auto* exitAnim = new QVariantAnimation(this);
                exitAnim->setDuration(kBase);
                exitAnim->setEasingCurve(easeInOut());
                exitAnim->setStartValue(1.0);
                exitAnim->setEndValue(0.0);
                connect(exitAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                    const qreal t = v.toReal();
                    opacity_ = t;
                    offsetY_ = -10.0 * (1.0 - t);
                    update();
                });
                connect(exitAnim, &QVariantAnimation::finished, this, &QObject::deleteLater);
                exitAnim->start(QAbstractAnimation::DeleteWhenStopped);
            });
        });
        enterAnim->start(QAbstractAnimation::DeleteWhenStopped);
    }

protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (obj == parentWidget() && event->type() == QEvent::Resize) {
            reposition();
        }
        return QWidget::eventFilter(obj, event);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setOpacity(qBound<qreal>(0.0, opacity_, 1.0));

        const QRectF pill = QRectF(rect()).adjusted(12.0, 12.0 + offsetY_, -12.0, -12.0 + offsetY_);
        const qreal radius = qMin(pill.height() / 2.0, 18.0);

        // 柔和双层阴影
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(15, 23, 42, 26));
        p.drawRoundedRect(pill.translated(0.0, 4.0).adjusted(-2.0, -1.0, 2.0, 3.0), radius + 2.0, radius + 2.0);
        p.setBrush(QColor(15, 23, 42, 42));
        p.drawRoundedRect(pill.translated(0.0, 2.0), radius, radius);

        QColor bg;
        QColor border;
        QColor accent;
        QString glyph;
        switch (tone_) {
            case ToastTone::Success:
                bg = QColor(6, 78, 59, 240);
                border = QColor(52, 211, 153, 140);
                accent = QColor(52, 211, 153);
                glyph = QStringLiteral("✓");
                break;
            case ToastTone::Warning:
                bg = QColor(120, 53, 15, 240);
                border = QColor(251, 191, 36, 150);
                accent = QColor(251, 191, 36);
                glyph = QStringLiteral("!");
                break;
            case ToastTone::Info:
            default:
                bg = QColor(15, 23, 42, 238);
                border = QColor(56, 189, 248, 130);
                accent = QColor(56, 189, 248);
                glyph = QStringLiteral("i");
                break;
        }

        p.setBrush(bg);
        p.setPen(QPen(border, 1.0));
        p.drawRoundedRect(pill, radius, radius);

        // 左侧圆润状态徽章
        const qreal badgeD = 20.0;
        const QRectF badge(pill.left() + 14.0, pill.center().y() - badgeD / 2.0, badgeD, badgeD);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawEllipse(badge);

        QFont gf = font();
        gf.setPixelSize(12);
        gf.setWeight(QFont::Bold);
        p.setFont(gf);
        p.setPen(QColor(15, 23, 42));
        p.drawText(badge, Qt::AlignCenter, glyph);

        // 提示正文
        const QRectF textRect(badge.right() + 10.0, pill.top() + 4.0,
                              pill.right() - badge.right() - 26.0, pill.height() - 8.0);
        p.setFont(font());
        p.setPen(QColor(248, 250, 252));
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, text_);
    }

private:
    void reposition() {
        if (QWidget* host = parentWidget()) {
            const int x = (host->width() - width()) / 2;
            const int y = 18;
            move(qMax(0, x), y);
        }
    }

    QString text_;
    ToastTone tone_;
    int holdMs_ = 2400;
    qreal opacity_ = 0.0;
    qreal offsetY_ = -12.0;
};

}  // namespace

void showToast(QWidget* host, const QString& text, ToastTone tone, int holdMs) {
    if (host == nullptr || text.trimmed().isEmpty()) return;
    QWidget* target = host->window() != nullptr ? host->window() : host;
    // 若同窗口已有正在展示的 Toast，先优雅清理，避免叠影
    const auto existing = target->findChildren<QWidget*>(
        QStringLiteral("motion_floating_toast"), Qt::FindDirectChildrenOnly);
    for (QWidget* old : existing) {
        old->hide();
        old->deleteLater();
    }
    new FloatingToast(target, text, tone, holdMs);
}

}  // namespace travel::ui::motion
