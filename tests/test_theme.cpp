// tests/test_theme.cpp
// 主题引擎自检：颜色换算的正确性，以及「来回切换不漂移」。
//
// 为什么值得单独测：主题是运行期切换的，控件样式会被换算很多次。
// 一旦换算不幂等、或者「原始样式」被换算后的值覆盖，
// 用户来回切几次主题，颜色就会越漂越远——这种 bug 只在肉眼反复切换时才看得见，
// 靠截图验收是抓不住的。
#include <QApplication>
#include <QString>
#include <QWidget>
#include <cstdio>

#include "app_settings.h"
#include "theme.h"

namespace {

int gFailures = 0;

void check(bool ok, const QString& what, const QString& detail = QString()) {
    if (ok) {
        fprintf(stderr, "PASS  %s\n", qPrintable(what));
        fflush(stderr);
        return;
    }
    ++gFailures;
    fprintf(stderr, "FAIL  %s   %s\n", qPrintable(what), qPrintable(detail));
    fflush(stderr);
}

}  // namespace

int main(int argc, char** argv) {
    // 必须用主题感知的 QApplication：普通 QApplication::notify 拦不到控件的
    // StyleChange，测试里的「首次 setStyleSheet 就被换算」这一条会失真。
    QApplication* appPtr = travel::ui::createThemedApplication(argc, argv);
    QApplication& app = *appPtr;
    Q_UNUSED(app);

    using travel::ui::AppSettings;
    using travel::ui::ThemeManager;

    // 测试会改主题偏好，跑完要还回去
    const AppSettings::ThemeMode saved = AppSettings::themeMode();

    // ------------------------------------------------------------------
    // 1. 换算按「属性语义」走，而不是按色值
    // ------------------------------------------------------------------
    {
        const QString qss = QStringLiteral(
            "QWidget { background:#FFFFFF; color:#FFFFFF; border:1px solid #E2E8F0; }");
        const QString dark = ThemeManager::rewriteColors(qss, true);
        // 背景的白 → 深色卡片
        check(!dark.contains(QStringLiteral("background:#FFFFFF")),
              QStringLiteral("深色模式：白色背景被换成深色卡片"), dark);
        // 文字的白 → 必须还是白（深色按钮上的白字）
        check(dark.contains(QStringLiteral("color:#FFFFFF")),
              QStringLiteral("深色模式：白色文字保持白色"), dark);
        // 描边 → 深色描边
        check(dark.contains(QStringLiteral("#263145")),
              QStringLiteral("深色模式：浅色描边被换成深色描边"), dark);
    }

    // ------------------------------------------------------------------
    // 2. 渐变色标不能被换（stop:0 #2A5BF7 不是背景，是色标）
    // ------------------------------------------------------------------
    {
        const QString qss = QStringLiteral(
            "QProgressBar::chunk { background: qlineargradient(stop:0 #2A5BF7, stop:1 #0BA5C7); }");
        const QString dark = ThemeManager::rewriteColors(qss, true);
        check(dark.contains(QStringLiteral("stop:0 #2A5BF7")) &&
                  dark.contains(QStringLiteral("stop:1 #0BA5C7")),
              QStringLiteral("深色模式：渐变色标原样保留"), dark);
    }

    // ------------------------------------------------------------------
    // 3. 换算幂等：换两次 = 换一次
    // ------------------------------------------------------------------
    {
        const QString qss = QStringLiteral(
            "QWidget { background:#FFFFFF; color:#0F172A; border:1px solid #CBD5E1; }"
            "QLabel { background:#F8FAFC; color:#64748B; }");
        const QString once = ThemeManager::rewriteColors(qss, true);
        const QString twice = ThemeManager::rewriteColors(once, true);
        check(once == twice, QStringLiteral("深色换算幂等"), QStringLiteral("%1 vs %2").arg(once, twice));

        const QString lightOnce = ThemeManager::rewriteColors(qss, false);
        const QString lightTwice = ThemeManager::rewriteColors(lightOnce, false);
        check(lightOnce == lightTwice, QStringLiteral("浅色换算幂等"),
              QStringLiteral("%1 vs %2").arg(lightOnce, lightTwice));
    }

    // ------------------------------------------------------------------
    // 4. 浅色模式把刺眼的纯白压成近白
    // ------------------------------------------------------------------
    {
        const QString light = ThemeManager::rewriteColors(
            QStringLiteral("QWidget { background:#FFFFFF; }"), false);
        check(!light.contains(QStringLiteral("#FFFFFF")),
              QStringLiteral("浅色模式：纯白背景被柔化成近白"), light);
    }

    // ------------------------------------------------------------------
    // 5. 来回切换必须回到原样（这一条挡住「原始样式被换算值覆盖」的回归）
    // ------------------------------------------------------------------
    {
        ThemeManager& mgr = ThemeManager::instance();
        mgr.bootstrap();
        // 先把主题钉到浅色：测试不能受本机偏好影响（别人可能把偏好设成深色）
        mgr.setMode(AppSettings::ThemeMode::kLight);

        QWidget probe;
        probe.setStyleSheet(QStringLiteral(
            "QWidget { background:#FFFFFF; color:#0F172A; border:1px solid #E2E8F0; }"));
        const QString lightState = probe.styleSheet();

        mgr.setMode(AppSettings::ThemeMode::kDark);
        const QString darkState = probe.styleSheet();
        check(darkState != lightState, QStringLiteral("切到深色后样式确实变了"));
        check(darkState.contains(QStringLiteral("#0D1420")) ||
                  darkState.contains(QStringLiteral("#151D2C")),
              QStringLiteral("深色下背景换成了深色卡片"), darkState);

        mgr.setMode(AppSettings::ThemeMode::kLight);
        const QString backState = probe.styleSheet();
        check(backState == lightState, QStringLiteral("切回浅色后完全回到原样"),
              QStringLiteral("%1 vs %2").arg(backState, lightState));

        mgr.setMode(AppSettings::ThemeMode::kDark);
        mgr.setMode(AppSettings::ThemeMode::kLight);
        check(probe.styleSheet() == lightState, QStringLiteral("反复切换多次仍然稳定"),
              probe.styleSheet());
    }

    // 还回原来的偏好
    ThemeManager::instance().setMode(saved);

    if (gFailures == 0) {
        fprintf(stderr, "theme tests: all passed\n");
        return 0;
    }
    fprintf(stderr, "theme tests: %d failed\n", gFailures);
    return 1;
}
