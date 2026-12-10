// tests/anchor_probe.cpp —— 验证富文本里的「按钮」真的能被点到、而且点完能被正确解读
//
// 为什么需要这个探针：评论区的 👍/👎/回复 不是真按钮，而是 <a href='react:like:7'>
// 这种自定义 scheme 的锚点。这套做法成立的前提有四条，任何一条不成立，功能就是死的，
// 而截图完全看不出来：
//   ① QTextBrowser 必须 setOpenLinks(false)，否则点锚点会被当成外链；
//   ② 点击必须真的发出 anchorClicked 信号（自定义 scheme 也不例外）；
//   ③ 锚点必须能被 QTextBrowser::anchorAt 命中（HTML 写成表格套锚点时容易解析丢）；
//   ④ 收到 href 之后的解析必须认得出来——②③ 都通过、解析却按老格式读，
//      依然会静默 return，用户看到的就是「点了没反应」。
// 第 ④ 条曾经真的翻过车：生成端写 react:like:7，解析端按 react:1:7 读，
// 于是点赞和回复全是死的。所以下面既测点击，也直接测 parseCommentHref。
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

#include "ui/comment_action.h"

namespace {

using travel::ui::CommentAction;
using travel::ui::commentHref;
using travel::ui::parseCommentHref;

int g_fail = 0;

void check(bool ok, const QString& what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
    if (!ok) ++g_fail;
}

// 和 diary_main_window.cpp 里 commentPill() 生成的结构保持一致，
// 否则测的是另一段 HTML，等于没测。href 则直接调生产代码的 commentHref()。
QString buildHtml() {
    const char* pill =
        "<a href='%1' style='text-decoration:none;'>"
        "<span style='background:#dbeafe;color:#1d4ed8;padding:2px 9px;border-radius:9px;"
        "font-size:12px;font-weight:600;'>%2</span></a>";
    QString html = "<table width='100%' cellspacing='0' cellpadding='9' bgcolor='#ffffff'>"
                   "<tr><td><span style='font-weight:bold;'>林浅浅</span> 评论正文<br/>";
    html += QString(pill).arg(commentHref(CommentAction::Like, 7), QString::fromUtf8("👍 3"));
    html += "&nbsp;";
    html += QString(pill).arg(commentHref(CommentAction::Dislike, 7), QString::fromUtf8("👎 1"));
    html += "&nbsp;";
    html += QString(pill).arg(commentHref(CommentAction::Reply, 7), QString::fromUtf8("回复"));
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

// 模拟点击某个 pill，返回解析后的动作（走的是界面里同一套解析）
CommentAction clickPill(QTextBrowser& browser, CommentAction::Kind kind, const QString& label) {
    const QString href = commentHref(kind, 7);
    const int pos = findHrefPosition(browser.document(), href);
    check(pos >= 0, QStringLiteral("文档里能找到「%1」锚点（href=%2）").arg(label, href));
    if (pos < 0) return CommentAction{};

    QTextCursor cursor = browser.textCursor();
    cursor.setPosition(pos + 1);
    const QPoint point = browser.cursorRect(cursor).center();
    check(browser.anchorAt(point) == href,
          QStringLiteral("anchorAt 命中「%1」（实际=%2）").arg(label, browser.anchorAt(point)));

    QString clicked;
    auto conn = QObject::connect(&browser, &QTextBrowser::anchorClicked,
                                 [&clicked](const QUrl& url) { clicked = url.toString(); });
    clickAt(browser.viewport(), point);
    QCoreApplication::processEvents();
    QObject::disconnect(conn);
    check(clicked == href, QStringLiteral("点击「%1」收到 anchorClicked（实际=%2）").arg(label, clicked));
    return parseCommentHref(clicked);
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // ④ 解析器本身：三种合法形状 + 若干非法输入
    {
        const CommentAction like = parseCommentHref(QStringLiteral("react:like:7"));
        check(like.kind == CommentAction::Like && like.commentId == 7,
              QStringLiteral("解析 react:like:7 → 点赞 #7"));
        const CommentAction dislike = parseCommentHref(QStringLiteral("react:dislike:7"));
        check(dislike.kind == CommentAction::Dislike && dislike.commentId == 7,
              QStringLiteral("解析 react:dislike:7 → 点踩 #7"));
        const CommentAction reply = parseCommentHref(QStringLiteral("reply:7"));
        check(reply.kind == CommentAction::Reply && reply.commentId == 7,
              QStringLiteral("解析 reply:7 → 回复 #7（只有两段，不能要求三段）"));
        const CommentAction legacy = parseCommentHref(QStringLiteral("react:1:7"));
        check(legacy.kind == CommentAction::Like, QStringLiteral("老写法 react:1:7 仍认作点赞"));
        check(parseCommentHref(QString()).kind == CommentAction::None,
              QStringLiteral("空 href 判为无动作"));
        check(parseCommentHref(QStringLiteral("react:like:0")).kind == CommentAction::None,
              QStringLiteral("id=0 判为无动作（评论没 id 时不能瞎投票）"));
        check(parseCommentHref(QStringLiteral("unknown:like:7")).kind == CommentAction::None,
              QStringLiteral("未知动作判为无动作"));
    }

    QTextBrowser browser;
    browser.resize(640, 320);
    // ①②：关掉内建链接处理，锚点才会走信号
    browser.setOpenLinks(false);
    browser.setOpenExternalLinks(false);
    browser.setHtml(buildHtml());
    browser.show();
    QCoreApplication::processEvents();

    // ③ + ④：真点一遍，并且确认点完解析出的动作是对的
    const CommentAction liked = clickPill(browser, CommentAction::Like, QStringLiteral("👍"));
    check(liked.kind == CommentAction::Like && liked.commentId == 7,
          QStringLiteral("点击 👍 解析为点赞 #7"));

    const CommentAction disliked = clickPill(browser, CommentAction::Dislike, QStringLiteral("👎"));
    check(disliked.kind == CommentAction::Dislike && disliked.commentId == 7,
          QStringLiteral("点击 👎 解析为点踩 #7"));

    // 三个 pill 挤在同一行，最容易互相压到，所以回复单独再点一次
    const CommentAction replied = clickPill(browser, CommentAction::Reply, QStringLiteral("回复"));
    check(replied.kind == CommentAction::Reply && replied.commentId == 7,
          QStringLiteral("点击「回复」解析为回复 #7"));

    std::printf("\n=== 汇总：失败 %d 项 ===\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
