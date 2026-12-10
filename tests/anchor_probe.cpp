// tests/anchor_probe.cpp —— 验证富文本里的「按钮」真的能被点到
//
// 为什么需要这个探针：评论区的 👍/👎/回复 不是真按钮，而是 <a href='react:like:7'>
// 这种自定义 scheme 的锚点。这套做法成立的前提有三条，任何一条不成立，
// 功能就是死的，而截图完全看不出来：
//   ① QTextBrowser 必须 setOpenLinks(false)，否则点锚点会被当成外链；
//   ② 点击必须真的发出 anchorClicked 信号（自定义 scheme 也不例外）；
//   ③ 锚点必须能被 QTextBrowser::anchorAt 命中（HTML 写成表格套锚点时容易解析丢）。
//
// 这个探针用真实控件 + 合成鼠标事件走一遍，不依赖真人手点。
// 不进 ctest：需要 GUI 平台插件，CI 上可能没有。

#include <QApplication>
#include <QMouseEvent>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextFragment>
#include <QUrl>

#include <cstdio>

namespace {

int g_fail = 0;

void check(bool ok, const QString& what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
    if (!ok) ++g_fail;
}

// 和 diary_main_window.cpp 里 commentPill() 生成的结构保持一致，
// 否则测的是另一段 HTML，等于没测。
QString buildHtml() {
    const char* pill =
        "<a href='%1' style='text-decoration:none;'>"
        "<span style='background:#dbeafe;color:#1d4ed8;padding:2px 9px;border-radius:9px;"
        "font-size:12px;font-weight:600;'>%2</span></a>";
    QString html = "<table width='100%' cellspacing='0' cellpadding='9' bgcolor='#ffffff'>"
                   "<tr><td><span style='font-weight:bold;'>林浅浅</span> 评论正文<br/>";
    html += QString(pill).arg("react:like:7", QString::fromUtf8("👍 3"));
    html += "&nbsp;";
    html += QString(pill).arg("react:dislike:7", QString::fromUtf8("👎 1"));
    html += "&nbsp;";
    html += QString(pill).arg("reply:7", QString::fromUtf8("回复"));
    html += "</td></tr></table>";
    return html;
}

// 在文档里找到 href 对应的字符位置（用锚点所在位置前的光标位置代替点击点）
int findHrefPosition(const QTextDocument* doc, const QString& href) {
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment frag = it.fragment();
            if (!frag.isValid()) continue;
            if (frag.charFormat().anchorHref() == href) return frag.position();
        }
    }
    return -1;
}

void clickAt(QWidget* widget, const QPoint& pos) {
    const QPoint global = widget->mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(widget, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(widget, &release);
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    QTextBrowser browser;
    browser.resize(640, 320);
    // ①②：关掉内建链接处理，锚点才会走信号
    browser.setOpenLinks(false);
    browser.setOpenExternalLinks(false);
    browser.setHtml(buildHtml());
    browser.show();
    QCoreApplication::processEvents();

    QString clicked;
    QObject::connect(&browser, &QTextBrowser::anchorClicked,
                     [&clicked](const QUrl& url) { clicked = url.toString(); });

    const QString likeHref = QStringLiteral("react:like:7");
    const int pos = findHrefPosition(browser.document(), likeHref);
    check(pos >= 0, QStringLiteral("文档里能找到 👍 锚点（href=%1）").arg(likeHref));
    if (pos < 0) {
        std::printf("[FAIL] 锚点没渲染出来，后面的点击测试没有意义\n");
        return 1;
    }

    // ③：把光标放到锚点内，取它的屏幕矩形中心作为点击点
    QTextCursor cursor = browser.textCursor();
    cursor.setPosition(pos + 1);
    const QRect rect = browser.cursorRect(cursor);
    const QPoint point = rect.center();

    check(browser.anchorAt(point) == likeHref,
          QStringLiteral("anchorAt 命中 👍（实际=%1）").arg(browser.anchorAt(point)));

    clicked.clear();
    clickAt(browser.viewport(), point);
    QCoreApplication::processEvents();
    check(clicked == likeHref,
          QStringLiteral("点击后 anchorClicked 收到 %1（实际=%2）").arg(likeHref, clicked));

    // 顺带确认「回复」按钮也通：三个 pill 挤在同一行，最容易互相压到
    clicked.clear();
    const int replyPos = findHrefPosition(browser.document(), QStringLiteral("reply:7"));
    check(replyPos >= 0, QStringLiteral("文档里能找到「回复」锚点"));
    if (replyPos >= 0) {
        QTextCursor c2 = browser.textCursor();
        c2.setPosition(replyPos + 1);
        const QPoint p2 = browser.cursorRect(c2).center();
        check(browser.anchorAt(p2) == QStringLiteral("reply:7"),
              QStringLiteral("anchorAt 命中「回复」（实际=%1）").arg(browser.anchorAt(p2)));
        clickAt(browser.viewport(), p2);
        QCoreApplication::processEvents();
        check(clicked == QStringLiteral("reply:7"),
              QStringLiteral("点击「回复」收到 anchorClicked（实际=%1）").arg(clicked));
    }

    std::printf("\n=== 汇总：失败 %d 项 ===\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
