#pragma once

// 评论区「按钮」的协议：富文本里没有真按钮，👍 / 👎 / 回复 都是带自定义 href 的锚点。
// 生成端（buildCommentsHtml）和消费端（onCommentAnchorClicked）如果各写一套格式，
// 就会重演「生成的是 react:like:7，解析却按 react:1:7 去读」这种静默失效：
// 点下去既没报错也没变化，从界面上完全看不出来。
// 所以格式只在这里定义一次，两边都调这里的函数。

#include <QChar>
#include <QString>
#include <QStringList>

namespace travel::ui {

struct CommentAction {
    enum Kind { None, Like, Dislike, Reply };
    Kind kind = None;
    int commentId = 0;
};

// 生成 href：Like → react:like:7 / Dislike → react:dislike:7 / Reply → reply:7
inline QString commentHref(CommentAction::Kind kind, int commentId) {
    switch (kind) {
        case CommentAction::Like:
            return QStringLiteral("react:like:%1").arg(commentId);
        case CommentAction::Dislike:
            return QStringLiteral("react:dislike:%1").arg(commentId);
        case CommentAction::Reply:
            return QStringLiteral("reply:%1").arg(commentId);
        default:
            return QString();
    }
}

// 解析 href：动作看首段，评论 id 取末段（回复只有两段，不能再假定固定三段）。
// 中间段是票型文字 like / dislike，老写法 react:1:7 也继续认。
inline CommentAction parseCommentHref(const QString& href) {
    CommentAction out;
    const QStringList parts = href.split(QLatin1Char(':'));
    if (parts.size() < 2) return out;

    bool ok = false;
    const int id = parts.last().toInt(&ok);
    if (!ok || id <= 0) return out;

    const QString action = parts.at(0);
    if (action == QStringLiteral("reply")) {
        out.kind = CommentAction::Reply;
        out.commentId = id;
        return out;
    }
    if (action != QStringLiteral("react")) return out;

    const QString token = parts.size() >= 3 ? parts.at(1) : QString();
    int vote = 0;
    if (token == QStringLiteral("like")) {
        vote = 1;
    } else if (token == QStringLiteral("dislike")) {
        vote = -1;
    } else {
        vote = token.toInt();
    }
    if (vote == 1) {
        out.kind = CommentAction::Like;
    } else if (vote == -1) {
        out.kind = CommentAction::Dislike;
    } else {
        return out;
    }
    out.commentId = id;
    return out;
}

}  // namespace travel::ui
