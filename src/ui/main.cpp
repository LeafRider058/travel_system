// src/ui/main.cpp —— 个性化旅游系统统一入口
//
// 本文件是成员 A（路网导航）与成员 C（旅游日记社区）两个子系统的公共入口。
// 默认弹出模块选择器；也可用命令行参数直接进入某个模块。
//
// 用法：
//   travel_system.exe                       启动，弹出模块选择器
//   travel_system.exe --module=route        直接进入路网导航
//   travel_system.exe --module=diary        直接进入旅游日记社区
//   travel_system.exe --module=memberb      直接进入成员 B 的推荐 / 查询 / 周边 / 多用户
//   travel_system.exe --module=route --demo 路网导航并自动规划示例路径
//   travel_system.exe --module=memberb --demo --shot-dir shots/
//                                           驱动四个 Tab 并逐页截图（自检/报告配图）
//   travel_system.exe --module=route --shot out.png
//                                           截图后退出（用于报告配图/自检）

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDialog>
#include <QFont>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

#include "main_window.h"              // 成员 A：路网导航与地图
#include "member_b_main_window.h"      // 成员 B：推荐 / 查询 / 周边 / 多用户
#include "ui/diary_main_window.h"      // 成员 C：日记社区 + 压缩 + AIGC

namespace {

// 延时截取窗口内容后退出，用于报告配图与自检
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

// 模块选择器：标题 + 两个入口按钮。返回 "route" / "diary"，取消则返回空串。
QString chooseModule() {
    QDialog dialog;
    dialog.setWindowTitle(QStringLiteral("个性化旅游系统"));
    dialog.setMinimumWidth(460);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(28, 24, 28, 24);
    layout->setSpacing(14);

    auto* title = new QLabel(QStringLiteral("个性化旅游系统"), &dialog);
    QFont titleFont = title->font();
    titleFont.setPointSize(titleFont.pointSize() + 8);
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);

    auto* subtitle = new QLabel(
        QStringLiteral("北京邮电大学《数据结构》课程作业\n请选择要进入的子系统"), &dialog);
    subtitle->setStyleSheet(QStringLiteral("color:#666;"));
    layout->addWidget(subtitle);

    auto* line = new QFrame(&dialog);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    layout->addWidget(line);

    QString chosen;

    auto addEntry = [&](const QString& name, const QString& desc, const QString& id) {
        auto* button = new QPushButton(name, &dialog);
        button->setMinimumHeight(46);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolTip(desc);
        layout->addWidget(button);

        auto* hint = new QLabel(desc, &dialog);
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color:#888; font-size:11px;"));
        layout->addWidget(hint);

        QObject::connect(button, &QPushButton::clicked, &dialog, [&dialog, &chosen, id]() {
            chosen = id;
            dialog.accept();
        });
    };

    addEntry(QStringLiteral("路网导航  ·  单点 / 多点路线规划"),
             QStringLiteral("矢量地图、拥挤度时间轴、Dijkstra 与 A* 对比、"
                            "混合交通分层图、TSP 多点回路"),
             QStringLiteral("route"));

    addEntry(QStringLiteral("景点推荐与查询  ·  Top-K / 多关键字 / 周边 / 多用户"),
             QStringLiteral("最小堆 Top-K 动态推荐、Trie + 倒排多关键字检索、"
                            "真实路网距离的周边设施查询、多用户注册登录与兴趣画像"),
             QStringLiteral("memberb"));

    addEntry(QStringLiteral("旅游日记社区  ·  检索 / 压缩 / AIGC"),
             QStringLiteral("发布与浏览日记、哈希表精确查询、KMP 全文检索、"
                            "Huffman 与 LZ77 压缩对比、旅游动画生成"),
             QStringLiteral("diary"));

    layout->addStretch(1);

    auto* footer = new QLabel(QStringLiteral("也可用 --module=route|memberb|diary 跳过此页"), &dialog);
    footer->setStyleSheet(QStringLiteral("color:#aaa; font-size:10px;"));
    layout->addWidget(footer);

    if (dialog.exec() != QDialog::Accepted) return QString();
    return chosen;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("travel_system"));
    app.setOrganizationName(QStringLiteral("BUPT-DataStructure"));

    QFont font(QStringLiteral("Microsoft YaHei"), 9);
    app.setFont(font);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("基于大模型的个性化旅游系统"));
    parser.addHelpOption();

    QCommandLineOption moduleOption(QStringLiteral("module"),
                                    QStringLiteral("直接进入模块：route、memberb 或 diary"),
                                    QStringLiteral("name"));
    QCommandLineOption shotOption(QStringLiteral("shot"),
                                  QStringLiteral("保存界面截图到指定文件后退出（route / memberb 模块）"),
                                  QStringLiteral("path"));
    QCommandLineOption demoOption(QStringLiteral("demo"),
                                  QStringLiteral("自动演示：route 规划示例路径 / memberb 逐页截图"));
    QCommandLineOption shotDirOption(QStringLiteral("shot-dir"),
                                     QStringLiteral("memberb --demo 的截图输出目录"),
                                     QStringLiteral("dir"));
    parser.addOption(moduleOption);
    parser.addOption(shotOption);
    parser.addOption(demoOption);
    parser.addOption(shotDirOption);
    parser.process(app);

    QString module = parser.value(moduleOption).trimmed().toLower();
    if (module != QStringLiteral("route") && module != QStringLiteral("memberb") &&
        module != QStringLiteral("diary")) {
        module = chooseModule();
        if (module.isEmpty()) return 0;  // 用户关闭了选择器
    }

    // ---- 成员 C：旅游日记社区 ----
    if (module == QStringLiteral("diary")) {
        travel::ui::DiaryMainWindow window;
        window.show();
        if (parser.isSet(shotOption)) {
            scheduleScreenshot(&window, parser.value(shotOption), 1400);
        }
        return app.exec();
    }

    // ---- 成员 B：推荐 / 查询 / 周边 / 多用户 ----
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

    // ---- 成员 A：路网导航 ----
    MainWindow window;
    window.show();

    if (parser.isSet(demoOption)) {
        QTimer::singleShot(200, &window, &MainWindow::runDemo);
    }

    if (parser.isSet(shotOption)) {
        scheduleScreenshot(&window, parser.value(shotOption), 900);
    }

    return app.exec();
}
