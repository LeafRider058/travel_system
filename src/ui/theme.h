// src/ui/theme.h
// 主题系统：浅色 / 深色两套皮肤，支持运行期切换（不重启）。
//
// ---------------------------------------------------------------------------
// 为什么不是「把 274 处硬编码颜色全改成 token」
// ---------------------------------------------------------------------------
// 各页面 QSS 里直接写死了 hex（历史沉淀，274 处 setStyleSheet 调用）。
// 全量改成 token 引用虽然最干净，但改动面极大、回归风险高，且很多颜色
// 只在一个控件出现一次，为它单独造一个 token 反而是过度设计。
//
// 这里换一条路：**按 CSS 属性语义做颜色换算**。
// 同一段 QSS 交给换算器，它先认出每个颜色出现在什么属性上，再决定换成什么：
//
//   color:#FFFFFF      （深色卡片上的白字）  → 保持白色
//   background:#FFFFFF （浅色画布上的白卡片）→ 换成深色卡片
//
// 关键在于「同一个色值在不同属性上必须是不同结果」，所以换算必须看属性名，
// 不能只看色值。这也是不用「全局翻转色相」的原因——那会把品牌蓝也翻掉。
//
// ---------------------------------------------------------------------------
// 五条设计约束
// ---------------------------------------------------------------------------
// 1. **只换该换的**：暗底上的白字保持白色；品牌蓝、品牌绿在深色模式仍然成立，
//    只在「当文字用」时提亮，「当按钮底色用」时基本不动。
// 2. **深色作用域整块跳过**：侧栏 / Hero / 登录左栏本来就是深底自绘，
//    里面的白字、玻璃按钮是按深底设计的，深色模式下原样保留，
//    绝不能被当成「浅底上的深色文字」去翻转。
// 3. **永远从原始样式重放**：控件的原始（浅色）样式表被登记下来，
//    切主题时从它重新算，来回切不会越换越偏。
// 4. **token 只存浅色值**：ink/line/bg/brand 这些 token 在运行时**不改**，
//    深色值只存在于换算表里。这样控件在深色模式下新建时，QSS 里烘进去的
//    仍然是浅色 token，换算器照样认识；如果改 token，新建控件就会把
//    「深色值」当成「浅色值」再翻一次，必然漂移。
// 5. **浅色模式也要柔化**：纯白 #FFFFFF 大面积铺开会反光刺眼，
//    浅色模式同样走一遍换算，把白卡片换成近白、把画布压成灰蓝。
#pragma once

#include <QColor>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QWidget>

#include "app_settings.h"  // ThemeMode
#include "app_theme.h"     // ink / line / bg / brand / deep 设计 token

class QApplication;

namespace travel::ui {

// 主题模式本身是一份「本机偏好」，所以枚举体定义在 AppSettings 里；
// 这里做个短别名，主题管理器内部写起来不用一路带着 AppSettings:: 前缀。
using ThemeMode = AppSettings::ThemeMode;

// ---------------------------------------------------------------------------
// 主题感知的 QApplication
//
// 为什么需要它：`qApp->installEventFilter()` 只能收到**发给 QApplication 自身**
// 的事件，收不到各个控件的事件——这是 Qt 的语义，不是配置问题。
// 而「窗口构造期间每一个控件的 setStyleSheet」恰恰必须被拦住，
// 否则启动时读到的深色偏好对控件级样式完全无效（重启后主题会丢）。
//
// QApplication::notify() 是所有事件的必经之路，在这里拦才真正拦得住。
// main() 必须用它，不能直接 new QApplication。
// ---------------------------------------------------------------------------
QApplication* createThemedApplication(int& argc, char** argv);

// ---------------------------------------------------------------------------
// 颜色换算器 + 主题管理器
// ---------------------------------------------------------------------------
class ThemeManager : public QObject {
    Q_OBJECT

public:
    static ThemeManager& instance();

    ThemeMode mode() const { return mode_; }
    bool isDark() const { return effectiveMode_ == ThemeMode::kDark; }

    // 切换主题：重刷全局样式表 + 重刷所有登记过的控件样式。
    // 同一个模式重复调用是空操作。
    // persist=false 时只影响本次运行，不写回本机偏好（命令行 --theme 用）。
    void setMode(ThemeMode mode, bool persist = true);

    // 启动时调用一次：读本机偏好 → 定下浅/深 → 铺全局样式 → 扫一遍已存在的控件。
    // 必须在 QApplication 构造之后、任何窗口构造之前调用。
    void bootstrap();

    // 对外样式入口。**所有 setStyleSheet 都应该走这里**，
    // 这样主题切换时才能重刷，且换算规则只有一处。
    // qss 传「原始（浅色）样式」；深色模式下会自动换算后应用。
    void setSheet(QWidget* w, const QString& qss);

    // 登记「永远是深底」的子树（侧栏 / Hero / 登录左栏）：
    // 其内部所有控件的样式在换算时整块跳过。
    void markDarkScope(QWidget* w);
    static bool inDarkScope(const QWidget* w);

    // 把一段 QSS 里的浅色硬编码换算成目标模式的颜色。
    // dark=false：浅色模式（顺带把刺眼的纯白压成近白）。
    // dark=true ：深色模式。
    static QString rewriteColors(const QString& qss, bool dark);

    // 事件入口（由 ThemedApplication::notify 调用）
    void onStyleChange(QObject* obj);
    void onWidgetAppear(QObject* obj);
    void onThemeChange();

signals:
    // 主题定下来了（启动时也会发一次）。自绘组件（地图）靠它重画——
    // 它们不经过 QSS，换算器覆盖不到。
    void themeChanged();

protected:
    // 拦截发往 QApplication 自身的事件（系统主题变化等）
    bool eventFilter(QObject* obj, QEvent* event) override;

private:
    ThemeManager();

    void refreshGlobal();
    void refreshAll();
    void applyMapSkin();
    void applySheet(QWidget* w, const QString& original);
    void resolveEffective();

    // 登记 / 取出原始样式。key 用裸指针便于查找，存活探针用 QPointer 单独存——
    // 控件销毁后 QPointer 自动置空，refreshAll 遍历时据此跳过，
    // 否则「关掉一个窗口再切主题」就会对已释放的内存调 setStyleSheet。
    void rememberSheet(QWidget* w, const QString& original);
    QString sheetOf(QWidget* w) const;
    bool hasSheet(QWidget* w) const;

    ThemeMode mode_ = ThemeMode::kLight;
    ThemeMode effectiveMode_ = ThemeMode::kLight;

    // 控件 → 原始（浅色）样式表，主题切换时据此重放
    QHash<QWidget*, QString> sheets_;
    QHash<QWidget*, QPointer<QWidget>> alive_;

    // 深色作用域（侧栏 / Hero / 登录左栏）。数量只有个位数，用列表线性查即可，
    // 换成 QPointer 是为了窗口销毁后不会因地址复用而误判。
    QList<QPointer<QWidget>> darkScopes_;

    // 换算过程中会再次触发 StyleChange，用它挡住递归
    bool applying_ = false;
};

}  // namespace travel::ui
