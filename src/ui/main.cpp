// src/ui/main.cpp —— 个性化旅游系统统一入口
//
// 默认启动一体化主窗口（左侧导航栏 + 首页概览 + 推荐/导航/日记三大模块无缝切换）。
// 同时保留命令行参数直接进入单模块或自动截图，兼容全部自动化验收脚本：
//   travel_system.exe                       启动一体化主窗口
//   travel_system.exe --module=route        直接进入路网导航
//   travel_system.exe --module=memberb      直接进入推荐 / 查询 / 周边 / 多用户
//   travel_system.exe --module=diary        直接进入旅游日记社区
//   travel_system.exe --shot out.png        延时截图后退出
//   travel_system.exe --splash --shot a.png 只截开屏动画的一帧
//   travel_system.exe --no-splash           跳过开屏，直接进界面
//   travel_system.exe --reset-splash        清除「已播放过」标记，下次启动重新按首次处理
//   travel_system.exe --theme=dark          强制深色 / light / system（覆盖本机偏好，截图用）
//
// 开屏播不播由「个人中心 → 设置 → 启动体验」的本机偏好决定（默认仅首次启动），
// 上面的命令行开关只做临时覆盖。

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QEventLoop>
#include <QFont>
#include <QTimer>

#include <memory>

#include "ai_chat_widget.h"           // AI 智游对话（Gemini / 多大模型）
#include "app_icons.h"
#include "app_settings.h"             // 本机偏好：开屏策略（首次 / 每次 / 关闭）
#include "app_theme.h"
#include "main_window.h"              // 路网导航与地图
#include "member_b_main_window.h"     // 推荐 / 查询 / 周边 / 多用户
#include "map_tiles.h"
#include "motion.h"                   // 统一动效层（页面切换 / 弹窗 / 按钮反馈）
#include "remote_store.h"             // 服务器存储配置（--server / 配置文件）
#include "common/startup_trace.h"  // 启动链路分段计时（TRAVEL_TRACE_STARTUP=1 开启）
#include "splash_screen.h"            // 开屏动画：AI 智算路网
#include "theme.h"                    // 主题（浅色 / 深色）换算与管理
#include "user_session.h"             // 记住账号（--remember / --forget-login）
#include "ui/diary_main_window.h"     // 日记社区 + 压缩 + AIGC
#include "unified_app_window.h"       // 一体化现代主窗口

namespace {

void scheduleScreenshot(QWidget* widget, const QString& path, int delayMs) {
    QTimer::singleShot(delayMs, widget, [widget, path]() {
        const QPixmap pix = widget->grab();
        if (pix.save(path)) {
            qInfo("screenshot saved: %s", qPrintable(path));
        } else {
            qWarning("failed to save screenshot: %s", qPrintable(path));
        }
        QCoreApplication::quit();
    });
}

}  // namespace

int main(int argc, char** argv) {
    // 界面缩放只能靠 QT_SCALE_FACTOR，而 Qt 只在 QApplication 构造时读一次，
    // 所以必须抢在 app 之前注入。QSettings 在这里读也是安全的：显式给了 org/app，
    // 不依赖 QCoreApplication 实例。
    travel::ui::AppSettings::applyUiScaleEnvironment();

    // 必须是主题感知的那一个：控件级 setStyleSheet 只能靠重写 notify() 拦住，
    // 换成普通 QApplication，深色偏好对控件样式就完全失效（见 theme.h）。
    QApplication* appPtr = travel::ui::createThemedApplication(argc, argv);
    QApplication& app = *appPtr;
    app.setApplicationName(QStringLiteral("travel_system"));
    app.setOrganizationName(QStringLiteral("BUPT-DataStructure"));

    QFont font(QStringLiteral("Microsoft YaHei UI"), 9);
    app.setFont(font);
    app.setWindowIcon(travel::ui::makeAppWindowIcon());

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("基于大模型的个性化旅游系统"));
    parser.addHelpOption();

    QCommandLineOption moduleOption(QStringLiteral("module"),
                                    QStringLiteral("直接进入单模块：route、memberb 或 diary"),
                                    QStringLiteral("name"));
    QCommandLineOption shotOption(QStringLiteral("shot"),
                                  QStringLiteral("保存界面截图到指定文件后退出"),
                                  QStringLiteral("path"));
    QCommandLineOption demoOption(QStringLiteral("demo"),
                                  QStringLiteral("自动演示：route 规划示例路径 / memberb 逐页截图"));
    QCommandLineOption shotDirOption(QStringLiteral("shot-dir"),
                                     QStringLiteral("memberb --demo 的截图输出目录"),
                                     QStringLiteral("dir"));
    QCommandLineOption layerOption(QStringLiteral("layer"),
                                   QStringLiteral("route 模块地图图层：2d / sat / vec"),
                                   QStringLiteral("mode"));
    QCommandLineOption focusOption(QStringLiteral("focus"),
                                   QStringLiteral("route 模块精准定位指定坐标：名称,lat,lon"),
                                   QStringLiteral("spec"));
    QCommandLineOption zoomOption(
        QStringLiteral("zoom-steps"),
        QStringLiteral("route 模块自检：连续放大 N 次（负数表示缩小）"),
        QStringLiteral("n"));
    QCommandLineOption metricOption(
        QStringLiteral("metric"),
        QStringLiteral("route 模块策略：dist / time / mixed"),
        QStringLiteral("mode"));
    QCommandLineOption hourOption(
        QStringLiteral("hour"),
        QStringLiteral("route 模块时间轴时刻（0.0 ~ 23.9，如 8.0 / 12.5 / 18.0）"),
        QStringLiteral("h"));
    QCommandLineOption serverOption(
        QStringLiteral("server"),
        QStringLiteral("指定服务器存储地址，如 http://47.93.87.66:8710（优先级最高，"
                       "其次环境变量 TS_SERVER_URL、config/server.json）"),
        QStringLiteral("url"));
    QCommandLineOption loginOption(QStringLiteral("login"),
                                   QStringLiteral("启动后以指定账号登录（演示/验收用）：用户名:口令"),
                                   QStringLiteral("user:password"));
    QCommandLineOption pageOption(QStringLiteral("page"),
                                  QStringLiteral("直达页面：主窗口 0 首页 / 1 推荐 / 2 导航 / 3 日记 / 4 AI / 5 个人中心 / 6 设置 / 7 管理后台 / 8 旅友广场；memberb 模式下为 Tab 序号"),
                                  QStringLiteral("index"));
    QCommandLineOption authTabOption(QStringLiteral("auth"),
                                     QStringLiteral("登录页初始标签：login（默认）或 register（截图/验收用）"),
                                     QStringLiteral("tab"));
    QCommandLineOption regionOption(
        QStringLiteral("region"),
        QStringLiteral("预置地区分类（演示/验收用）：省名，或 省名/市名，如 浙江省 或 浙江省/杭州市"),
        QStringLiteral("spec"));
    QCommandLineOption interestOption(
        QStringLiteral("interest"),
        QStringLiteral("预置推荐页兴趣标签（演示/验收用），如 上海 或 上海,亲子"),
        QStringLiteral("tags"));
    QCommandLineOption rememberOption(
        QStringLiteral("remember"),
        QStringLiteral("演示登录时同时勾选「记住账号」（用于验证下次启动自动登录）"));
    QCommandLineOption forgetLoginOption(
        QStringLiteral("forget-login"),
        QStringLiteral("启动时清除本机记住的账号（免登录令牌），回到未登录启动页"));
    QCommandLineOption splashOption(
        QStringLiteral("splash"),
        QStringLiteral("强制播放开屏动画，忽略设置里的「首次 / 每次 / 不播放」策略"));
    QCommandLineOption noSplashOption(QStringLiteral("no-splash"),
                                      QStringLiteral("跳过开屏动画，直接进入界面"));
    QCommandLineOption themeOption(
        QStringLiteral("theme"),
        QStringLiteral("界面主题：light / dark / system（覆盖本机偏好，验收截图用）"),
        QStringLiteral("mode"));
    QCommandLineOption resetSplashOption(
        QStringLiteral("reset-splash"),
        QStringLiteral("清除「本机已播放过」标记，下次启动重新按首次启动处理"));
    parser.addOption(moduleOption);
    parser.addOption(shotOption);
    parser.addOption(demoOption);
    parser.addOption(shotDirOption);
    parser.addOption(layerOption);
    parser.addOption(focusOption);
    parser.addOption(zoomOption);
    parser.addOption(metricOption);
    parser.addOption(hourOption);
    parser.addOption(serverOption);
    parser.addOption(loginOption);
    parser.addOption(pageOption);
    parser.addOption(authTabOption);
    parser.addOption(regionOption);
    parser.addOption(interestOption);
    parser.addOption(rememberOption);
    parser.addOption(forgetLoginOption);
    parser.addOption(splashOption);
    parser.addOption(noSplashOption);
    parser.addOption(resetSplashOption);
    parser.addOption(themeOption);
    parser.process(app);

    // 主题：读本机偏好（浅色 / 深色 / 跟随系统）→ 铺全局样式表。
    // 必须在任何窗口构造之前完成——窗口一建出来，控件的样式就会被
    // 主题管理器按当前模式登记并换算（见 theme.h）。
    travel::ui::ThemeManager::instance().bootstrap();
    ts::startupMark("主题就绪（全局样式表折算完成）");

    // 动效：读本机偏好后安装全局导演。截图 / 自动演示一律关闭——
    // 否则验收截图可能拍到过渡中的半透明帧，结果不确定。
    travel::ui::motion::install(&app);
    if (parser.isSet(shotOption) || parser.isSet(demoOption)) {
        travel::ui::motion::setEnabled(false);
    }

    // 命令行 --theme 覆盖本机偏好：只影响本次运行，不写回设置
    // （否则验收脚本截一次图就把用户的偏好改了）。
    if (parser.isSet(themeOption)) {
        const QString theme = parser.value(themeOption).trimmed().toLower();
        auto mode = travel::ui::AppSettings::ThemeMode::kLight;
        if (theme == QLatin1String("dark")) {
            mode = travel::ui::AppSettings::ThemeMode::kDark;
        } else if (theme == QLatin1String("system")) {
            mode = travel::ui::AppSettings::ThemeMode::kSystem;
        }
        travel::ui::ThemeManager::instance().setMode(mode, false);
    }

    // 演示 / 验收：把「已播放过」清掉，下一次启动就能重新看到首次启动的开屏
    if (parser.isSet(resetSplashOption)) {
        travel::ui::AppSettings::resetSplashFirstRun();
    }

    // 清除免登录记录必须发生在任何窗口构造之前（构造时就会尝试自动登录）
    if (parser.isSet(forgetLoginOption)) {
        travel::ui::UserSession::clearRememberedAccount();
    }

    // 必须在任何窗口构造之前生效：窗口构造时就会探测服务器并拉取数据
    if (parser.isSet(serverOption)) {
        const QString serverUrl = parser.value(serverOption);
        travel::net::RemoteStore::setGlobalOverride(serverUrl);
        travel::ui::setTileProxyBaseUrl(serverUrl);
    }

    // 演示登录：仍然走完整口令校验，失败时界面会照常显示行内错误
    const QString loginSpec = parser.value(loginOption);
    const int loginSep = loginSpec.indexOf(QLatin1Char(':'));
    const QString loginUser = loginSep > 0 ? loginSpec.left(loginSep) : QString();
    const QString loginPassword = loginSep > 0 ? loginSpec.mid(loginSep + 1) : QString();

    // 地区分类：省名 或 省名/市名
    const QString regionSpec = parser.value(regionOption).trimmed();
    const int regionSep = regionSpec.indexOf(QLatin1Char('/'));
    const QString regionProvince = regionSep > 0 ? regionSpec.left(regionSep) : regionSpec;
    const QString regionCity =
        regionSep > 0 ? regionSpec.mid(regionSep + 1).trimmed() : QString();

    // 模块名既支持 --module=memberb，也支持裸位置参数 `run.bat memberb`。
    // 后者是 run.bat / run.sh 用法说明里写的写法，若只认 --module 会被静默忽略。
    QString module = parser.value(moduleOption).trimmed().toLower();
    if (module.isEmpty()) {
        const QStringList positional = parser.positionalArguments();
        static const QStringList kKnownModules{
            QStringLiteral("chat"), QStringLiteral("diary"), QStringLiteral("memberb"),
            QStringLiteral("route")};
        for (const QString& arg : positional) {
            const QString candidate = arg.trimmed().toLower();
            if (kKnownModules.contains(candidate)) {
                module = candidate;
                break;
            }
        }
    }

    // ---- 单模块模式：AI 智游对话助手 ----
    if (module == QStringLiteral("chat")) {
        travel::ui::AiChatWidget window;
        window.setWindowTitle(QStringLiteral("智游 · AI 对话助手 (Google Gemini / 多大模型)"));
        window.resize(1240, 800);
        window.show();
        if (parser.isSet(demoOption)) {
            QTimer::singleShot(250, &window, &travel::ui::AiChatWidget::runDemo);
        }
        if (parser.isSet(shotOption)) {
            scheduleScreenshot(&window, parser.value(shotOption), 1200);
        }
        return app.exec();
    }

    // ---- 单模块模式：旅游日记社区 ----
    if (module == QStringLiteral("diary")) {
        travel::ui::DiaryMainWindow window;
        window.show();
        if (parser.isSet(demoOption)) {
            QTimer::singleShot(300, &window, &travel::ui::DiaryMainWindow::runAigcDemo);
        }
        if (parser.isSet(shotOption)) {
            const int delay = parser.isSet(demoOption) ? 13000 : 1400;
            scheduleScreenshot(&window, parser.value(shotOption), delay);
        }
        return app.exec();
    }

    // ---- 单模块模式：推荐 / 查询 / 周边 / 多用户 ----
    if (module == QStringLiteral("memberb")) {
        travel::ui::MemberBMainWindow window;
        if (!regionProvince.isEmpty()) window.selectRegion(regionProvince, regionCity);
        if (parser.isSet(interestOption)) {
            window.setInterestKeyword(parser.value(interestOption).trimmed());
        }
        window.show();
        if (parser.isSet(demoOption)) {
            const QString dir = parser.isSet(shotDirOption)
                                    ? parser.value(shotDirOption)
                                    : QStringLiteral("shots");
            QTimer::singleShot(600, &window, [&window, dir]() { window.runDemo(dir); });
        } else if (parser.isSet(shotOption)) {
            if (parser.isSet(pageOption)) {
                bool ok = false;
                const int tab = parser.value(pageOption).toInt(&ok);
                if (ok) window.showTab(tab);
            }
            if (!loginUser.isEmpty()) {
                window.loginWithFeedback(loginUser, loginPassword, parser.isSet(rememberOption));
            }
            scheduleScreenshot(&window, parser.value(shotOption), 1400);
        }
        return app.exec();
    }

    // ---- 单模块模式：路网导航 ----
    if (module == QStringLiteral("route")) {
        MainWindow window;
        const QString layer = parser.value(layerOption).trimmed().toLower();
        if (layer == QStringLiteral("sat")) {
            window.setMapLayer(1);
        } else if (layer == QStringLiteral("vec")) {
            window.setMapLayer(2);
        }
        const QString focusSpec = parser.value(focusOption).trimmed();
        if (!focusSpec.isEmpty()) {
            const QStringList parts = focusSpec.split(QLatin1Char(','));
            if (parts.size() >= 3) {
                window.focusAttraction(parts[0], QString(), parts[1].toDouble(), parts[2].toDouble(), false);
            }
        }
        if (!regionSpec.isEmpty()) {
            window.selectRegion(regionCity.isEmpty() ? regionProvince : regionCity);
        }
        if (parser.isSet(hourOption)) {
            bool ok = false;
            const double h = parser.value(hourOption).toDouble(&ok);
            if (ok) window.setClockHours(h);
        }
        if (parser.isSet(metricOption)) {
            const QString m = parser.value(metricOption).trimmed().toLower();
            if (m == QStringLiteral("dist") || m == QStringLiteral("0")) {
                window.setMetricStrategy(0);
            } else if (m == QStringLiteral("time") || m == QStringLiteral("1")) {
                window.setMetricStrategy(1);
            } else if (m == QStringLiteral("mixed") || m == QStringLiteral("multimodal") ||
                       m == QStringLiteral("2")) {
                window.setMetricStrategy(2);
            }
        }
        window.show();
        if (parser.isSet(zoomOption)) {
            const int steps = parser.value(zoomOption).toInt();
            QTimer::singleShot(700, &window, [&window, steps]() { window.applyZoomSteps(steps); });
        }
        if (parser.isSet(demoOption)) {
            QTimer::singleShot(300, &window, &MainWindow::runDemo);
        }
        if (parser.isSet(shotOption)) {
            scheduleScreenshot(&window, parser.value(shotOption), 2800);
        }
        return app.exec();
    }

    // ---- 默认：一体化现代桌面主窗口 ----
    // 播不播由「个人中心 → 设置 → 启动体验」决定（默认仅首次启动），命令行可覆盖：
    //   --splash 强制播；--no-splash 强制不播；截图 / 自动演示 / 单模块脚本一律不播，
    //   否则验收截图会拍到开屏而不是目标页面。
    const bool splashForced = parser.isSet(splashOption);
    const bool splashSuppressed = parser.isSet(noSplashOption) || parser.isSet(shotOption) ||
                                  parser.isSet(demoOption) || !module.isEmpty();
    const bool wantSplash =
        splashForced || (!splashSuppressed && travel::ui::AppSettings::shouldPlaySplash());

    std::unique_ptr<travel::ui::SplashScreen> splash;
    if (wantSplash) {
        splash = std::make_unique<travel::ui::SplashScreen>();
        splash->show();
    }

    // 开屏先上屏，再构造主窗口：构造过程（载入景点、建索引）会阻塞主线程几十毫秒，
    // 这段时间屏幕上是开屏的深色底，而不是一片桌面。
    travel::ui::UnifiedAppWindow unifiedWindow;
    ts::startupMark("主窗口构造完成（含各页面首次载入）");
    bool loginPassed = true;
    if (!loginUser.isEmpty()) {
        // 走完整的登录校验：本地模式校验摘要，服务器模式由服务端校验。
        // 失败时留在登录页并显示行内错误，不再额外切换页面（那会清掉错误状态）。
        loginPassed = unifiedWindow.loginForDemo(loginUser, loginPassword, parser.isSet(rememberOption));
    }
    if (loginPassed && parser.isSet(pageOption)) {
        bool ok = false;
        const int page = parser.value(pageOption).toInt(&ok);
        if (ok) {
            // 6 = 个人中心内部的设置页（本机偏好），导航仍高亮「个人中心」
            // 7 = 管理员专属控制中心（需先登录管理员账号）
            // 8 = 旅友广场与多端互通中心
            if (page == 6) {
                unifiedWindow.showSettingsPage();
            } else if (page == 7) {
                unifiedWindow.showAdminPage();
            } else if (page == 8) {
                unifiedWindow.showCommunityPage();
            } else if (page == 9) {
                unifiedWindow.showCommunityMessagesPage();
            } else {
                unifiedWindow.switchToPage(page);
            }
        }
    }
    if (parser.isSet(authTabOption)) {
        const QString tab = parser.value(authTabOption).trimmed().toLower();
        if (tab == QLatin1String("register")) {
            unifiedWindow.showRegisterTab();
        } else if (tab == QLatin1String("admin")) {
            unifiedWindow.showAdminAuthTab();
        }
    }
    if (!regionSpec.isEmpty()) {
        unifiedWindow.selectRegion(regionProvince, regionCity);
    }

    // 只截开屏：播到 1.6 s（主干线已描完、光标正在跑）存图后直接退出
    if (splash != nullptr && parser.isSet(shotOption)) {
        splash->captureAt(1600, parser.value(shotOption));
        splash->run();
        return 0;
    }

    if (parser.isSet(shotOption)) {
        // 截图不受物理屏幕尺寸限制：不真正上屏，但保留布局与绘制
        unifiedWindow.setAttribute(Qt::WA_DontShowOnScreen, true);
    }

    if (splash != nullptr) {
        // 主窗口在开屏开始淡出的那一刻 show，两层无缝衔接，中间不漏桌面
        splash->run([&unifiedWindow]() {
            unifiedWindow.show();
            ts::startupMark("首次上屏（开屏淡出时）");
            QTimer::singleShot(0, qApp, []() { ts::StartupTrace::instance().dump(); });
        });
        // 只有「按用户偏好播放」才记账；--splash 是强制预览，不该消耗首次启动的机会
        if (!splashForced) travel::ui::AppSettings::noteSplashCompleted();
        splash.reset();
        return app.exec();
    }

    unifiedWindow.show();
    ts::startupMark("首次上屏");
    // 事件循环一起来就把分段耗时打出来（两条启动路径都能覆盖）
    QTimer::singleShot(0, qApp, []() { ts::StartupTrace::instance().dump(); });
    if (parser.isSet(shotOption)) {
        scheduleScreenshot(&unifiedWindow, parser.value(shotOption), 900);
    }
    return app.exec();
}
