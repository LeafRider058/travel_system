// src/ui/motion.h
// 统一动效层：时长 / 缓动 token + 页面切换、面板展开、弹窗、按钮反馈、列表载入、开关。
//
// ---------------------------------------------------------------------------
// 设计约束（所有动效都必须遵守）
// ---------------------------------------------------------------------------
// 1. 时长只有三档：200 / 260 / 320 ms，不出现 200–350ms 之外的值；
// 2. 缓动只有两种：进入 / 反馈用 OutCubic（ease-out），往返 / 尺寸变化用 InOutCubic；
// 3. 动效只服务于「操作反馈」：不循环、不弹跳、不闪烁；
// 4. **功能优先**：动画过程中界面已经处在最终状态——
//    页面切换用「快照覆盖层」实现，覆盖层对鼠标透明，真实页面立即可点；
//    展开 / 收起结束后恢复控件原本的尺寸约束，不改变任何业务逻辑；
// 5. 可整体关闭：设置页开关、截图 / 演示模式、环境变量 TRAVEL_REDUCED_MOTION=1。
//    关闭后所有接口退化成「直接设置最终状态」，行为与没有动效时完全一致。
//
// 为什么不用 QSS transition：Qt 样式表没有 transition 属性，hover 颜色只能瞬切；
// 这里用 QVariantAnimation / QPropertyAnimation 在 QSS 之外补一层「过程」。
#pragma once

#include <QCheckBox>
#include <QColor>
#include <QEasingCurve>
#include <QList>
#include <QPointer>
#include <QWidget>

class QAbstractItemView;
class QApplication;
class QDialog;
class QStackedWidget;
class QTabWidget;
class QVariantAnimation;

namespace travel::ui::motion {

// ---- token ----------------------------------------------------------------
inline constexpr int kFast = 200;  // hover / 按下 / 开关
inline constexpr int kBase = 260;  // 页面切换 / 列表载入 / 弹窗
inline constexpr int kSlow = 320;  // 面板展开收起（位移更大）

inline QEasingCurve easeOut() { return QEasingCurve(QEasingCurve::OutCubic); }
inline QEasingCurve easeInOut() { return QEasingCurve(QEasingCurve::InOutCubic); }

// ---- 全局开关 --------------------------------------------------------------
bool enabled();
void setEnabled(bool on);

// 安装全局动效导演（按钮 hover/按下、卡片悬浮、弹窗淡入、列表载入、标签页切换）。
// main() 中 QApplication 构造后调用一次。
void install(QApplication* app);

// ---- 页面切换 --------------------------------------------------------------
enum class Axis {
    Vertical,    // 新页面自下而上轻微浮入（主导航）
    Horizontal,  // 按索引方向左右滑入（同级标签：登录 ↔ 注册）
    Fade,        // 只做淡入（整屏切换：登录门 → 主界面）
};
// 切换 QStackedWidget 当前页并播放过渡。动效关闭 / 控件未显示时等价于 setCurrentIndex。
void switchStack(QStackedWidget* stack, int index, Axis axis = Axis::Vertical);
void switchStack(QStackedWidget* stack, QWidget* page, Axis axis = Axis::Vertical);

// ---- 面板展开 / 收起 --------------------------------------------------------
// 高度 + 透明度一起过渡；结束后恢复控件原本的 min/max 高度约束。
// 动效关闭时等价于 setVisible(expanded)。
void setExpanded(QWidget* panel, bool expanded);

// ---- 轻提示（淡入淡出浮层 Toast）--------------------------------------------
// 替代生硬的模态 QMessageBox::information：在窗口顶部居中轻盈浮入，停留 holdMs 后
// 淡出销毁，全程对鼠标透明，不打断用户继续阅读或输入。
enum class ToastTone {
    Success,  // 翠绿成功反馈（评论/回复/发帖成功）
    Info,     // 科技蓝轻提示（引导/状态反馈）
    Warning,  // 琥珀提醒（含敏感词打码等）
};
void showToast(QWidget* host, const QString& text, ToastTone tone = ToastTone::Success,
               int holdMs = 2400);

// ---- 弹窗 ------------------------------------------------------------------
// 顶层弹窗淡出后再 done(result)。弹窗淡入由 install() 的全局导演自动处理。
void closeDialog(QDialog* dialog, int result);

// ---- 列表 / 卡片载入 --------------------------------------------------------
// 单个控件淡入（已有投影的卡片会先淡入内容，再把投影补回来）。
void fadeIn(QWidget* w, int delayMs = 0);
// 一组卡片按顺序错峰淡入（每张间隔 staggerMs）。
void reveal(const QList<QWidget*>& items, int staggerMs = 40);
// 列表 / 表格视口淡入（数据重新载入时调用；install() 也会对数据集重置自动触发）。
void fadeInView(QAbstractItemView* view);

// ---- 侧栏选中指示条 ---------------------------------------------------------
// 一块圆角高亮在导航按钮之间滑动，替代「选中项背景瞬切」。
class SlidingIndicator : public QWidget {
public:
    explicit SlidingIndicator(QWidget* host);
    void setTargets(const QList<QWidget*>& targets);
    void setCurrent(int index, bool animate = true);

protected:
    void paintEvent(QPaintEvent*) override;
    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    QRect targetRect(int index) const;
    void snap();

    QList<QPointer<QWidget>> targets_;
    int current_ = -1;
    QVariantAnimation* anim_ = nullptr;
};

// ---- 开关 ------------------------------------------------------------------
// QCheckBox 的「开关」外观：滑块 200ms ease-out 滑动、轨道颜色同步过渡。
// 继承 QCheckBox → toggled / setChecked / isChecked 语义完全不变，可直接替换。
class ToggleSwitch : public QCheckBox {
    Q_OBJECT
    Q_PROPERTY(qreal progress READ progress WRITE setProgress)

public:
    explicit ToggleSwitch(const QString& text = QString(), QWidget* parent = nullptr);

    qreal progress() const { return progress_; }
    void setProgress(qreal p);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override;
    bool hitButton(const QPoint& pos) const override;
    void checkStateSet() override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    void animateTo(bool checked);

    qreal progress_ = 0.0;  // 0 = 关，1 = 开
    qreal hover_ = 0.0;     // 悬停光晕强度
    QVariantAnimation* knobAnim_ = nullptr;
    QVariantAnimation* hoverAnim_ = nullptr;
};

}  // namespace travel::ui::motion
