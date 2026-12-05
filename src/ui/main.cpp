// src/ui/main.cpp —— 个性化旅游系统统一入口
//
// 默认启动一体化主窗口（左侧导航栏 + 首页概览 + 推荐/导航/日记三大模块无缝切换）。
// 同时保留命令行参数直接进入单模块或自动截图，兼容全部自动化验收脚本：
//   travel_system.exe                       启动一体化主窗口
//   travel_system.exe --module=route        直接进入路网导航
//   travel_system.exe --module=memberb      直接进入推荐 / 查询 / 周边 / 多用户
//   travel_system.exe --module=diary        直接进入旅游日记社区
//   travel_system.exe --shot out.png        延时截图后退出

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFont>
#include <QTimer>

#include "ai_chat_widget.h"           // AI 智游对话（Gemini / 多大模型）
#include "app_icons.h"
#include "app_theme.h"
#include "main_window.h"              // 路网导航与地图
#include "member_b_main_window.h"     // 推荐 / 查询 / 周边 / 多用户
#include "remote_store.h"             // 服务器存储配置（--server / 配置文件）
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
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("travel_system"));
    app.setOrganizationName(QStringLiteral("BUPT-DataStructure"));

    QFont font(QStringLiteral("Microsoft YaHei UI"), 9);
    app.setFont(font);
    app.setWindowIcon(travel::ui::makeAppWindowIcon());
    app.setStyleSheet(travel::ui::globalStyleSheet());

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
    QCommandLineOption serverOption(
        QStringLiteral("server"),
        QStringLiteral("指定服务器存储地址，如 http://47.93.87.66:8710（优先级最高，"
                       "其次环境变量 TS_SERVER_URL、config/server.json）"),
        QStringLiteral("url"));
    parser.addOption(moduleOption);
    parser.addOption(shotOption);
    parser.addOption(demoOption);
    parser.addOption(shotDirOption);
    parser.addOption(layerOption);
    parser.addOption(focusOption);
    parser.addOption(serverOption);
    parser.process(app);

    // 必须在任何窗口构造之前生效：窗口构造时就会探测服务器并拉取数据
    if (parser.isSet(serverOption)) {
        travel::net::RemoteStore::setGlobalOverride(parser.value(serverOption));
    }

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
        window.show();
        if (parser.isSet(demoOption)) {
            const QString dir = parser.isSet(shotDirOption)
                                    ? parser.value(shotDirOption)
                                    : QStringLiteral("shots");
            QTimer::singleShot(600, &window, [&window, dir]() { window.runDemo(dir); });
        } else if (parser.isSet(shotOption)) {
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
        window.show();
        if (parser.isSet(demoOption)) {
            QTimer::singleShot(300, &window, &MainWindow::runDemo);
        }
        if (parser.isSet(shotOption)) {
            scheduleScreenshot(&window, parser.value(shotOption), 2800);
        }
        return app.exec();
    }

    // ---- 默认：一体化现代桌面主窗口 ----
    travel::ui::UnifiedAppWindow unifiedWindow;
    unifiedWindow.show();
    if (parser.isSet(shotOption)) {
        scheduleScreenshot(&unifiedWindow, parser.value(shotOption), 900);
    }
    return app.exec();
}
