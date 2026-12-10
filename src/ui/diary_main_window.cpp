#include "ui/diary_main_window.h"
#include "ui/comment_action.h"

#include "theme.h"

#include <QBuffer>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegularExpression>
#include <QSplitter>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <sstream>
#include <unordered_set>

#include "aigc/llm_client.h"
#include "app_theme.h"
#include "core/compression.h"
#include "emoji_picker.h"
#include <QScrollBar>  // 点赞后恢复滚动位置（detailBrowser_->verticalScrollBar()）
#include "motion.h"
#include "services/user_service.h"
#include "user_session.h"

namespace travel::ui {

namespace {

// 评论区里一个「按钮」长这样：富文本没有真正的按钮，只能用带 href 的锚点伪装。
// 选中态换底色而不是换图标——图标一换，用户会以为点错了东西。
QString formatIpBadge(const std::string& rawIpLoc) {
    const QString loc = QString::fromStdString(rawIpLoc).trimmed();
    return QStringLiteral("IP属地：%1").arg(loc.isEmpty() ? QStringLiteral("未知") : loc);
}

QPixmap makeCircularAvatarPixmap(const QString& authorName, const QString& customPath, int sizePx) {
    const int dpr = 2;
    const int px = sizePx * dpr;
    QPixmap out(px, px);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    QPainterPath clip;
    clip.addEllipse(0, 0, px, px);
    p.setClipPath(clip);

    QImage img;
    if (!customPath.isEmpty() && QFileInfo::exists(customPath)) {
        img.load(customPath);
    }
    if (!img.isNull()) {
        const QImage scaled = img.scaled(px, px, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const int ox = (scaled.width() - px) / 2;
        const int oy = (scaled.height() - px) / 2;
        p.drawImage(0, 0, scaled, ox, oy, px, px);
    } else {
        static const QList<QPair<QColor, QColor>> kPalette = {
            {QColor(0x25, 0x63, 0xeb), QColor(0x06, 0xb6, 0xd4)},
            {QColor(0x7c, 0x3a, 0xed), QColor(0xec, 0x48, 0x99)},
            {QColor(0x05, 0x96, 0x69), QColor(0x10, 0xb9, 0x81)},
            {QColor(0xd9, 0x77, 0x06), QColor(0xf5, 0x9e, 0x0b)},
            {QColor(0xe1, 0x1d, 0x48), QColor(0xf9, 0x73, 0x16)},
            {QColor(0x02, 0x84, 0xc7), QColor(0x38, 0xbd, 0xf8)},
            {QColor(0x4f, 0x46, 0xe5), QColor(0x81, 0x8c, 0xf8)},
            {QColor(0x0d, 0x94, 0x88), QColor(0x2d, 0xd4, 0xbf)},
        };
        uint h = 2166136261u;
        for (QChar ch : authorName) {
            h ^= ch.unicode();
            h *= 16777619u;
        }
        const auto& colors = kPalette[static_cast<int>(h % static_cast<uint>(kPalette.size()))];
        QLinearGradient grad(0, 0, px, px);
        grad.setColorAt(0.0, colors.first);
        grad.setColorAt(1.0, colors.second);
        p.fillRect(0, 0, px, px, grad);

        const QString trimmed = authorName.trimmed();
        const QString initial = trimmed.isEmpty() ? QStringLiteral("游") : trimmed.left(1).toUpper();
        QFont f;
        f.setBold(true);
        f.setPixelSize(static_cast<int>(px * 0.48));
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRect(0, 0, px, px), Qt::AlignCenter, initial);
    }
    p.end();
    out.setDevicePixelRatio(dpr);
    return out;
}

QString makeAvatarDataUri(const QString& authorName, const QString& customPath, int sizePx) {
    static QHash<QString, QString> cache;
    const qint64 mtime = (!customPath.isEmpty() && QFileInfo::exists(customPath))
                             ? QFileInfo(customPath).lastModified().toMSecsSinceEpoch()
                             : 0;
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(authorName, customPath).arg(mtime).arg(sizePx);
    auto it = cache.constFind(key);
    if (it != cache.constEnd()) return it.value();

    const QPixmap pix = makeCircularAvatarPixmap(authorName, customPath, sizePx);
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    pix.save(&buf, "PNG");
    const QString uri = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(bytes.toBase64());
    if (cache.size() > 512) cache.clear();
    cache.insert(key, uri);
    return uri;
}

QString commentPill(const QString& href, const QString& label, bool active,
                    const char* activeBg, const char* activeFg) {
    const char* bg = active ? activeBg : "#f1f5f9";
    const char* fg = active ? activeFg : "#475569";
    return QStringLiteral(
               "<a href='%1' style='text-decoration:none;'>"
               "<span style='background:%2;color:%3;padding:2px 9px;border-radius:9px;"
               "font-size:12px;font-weight:600;'>%4</span></a>")
        .arg(href, QString::fromLatin1(bg), QString::fromLatin1(fg), label);
}

}  // namespace

QString DiaryMainWindow::currentVoterName() const {
    // 离线模式以左侧用户栏里的账号身份投票（users.csv 用户名唯一）；
    // 服务器模式投票本身要令牌，这里返回的名字只用于界面判断「我赞过没有」。
    const QString fromCombo =
        userCombo_ != nullptr ? userCombo_->currentText().section(' ', 0, 0).trimmed() : QString();
    if (!selectedUserName_.isEmpty()) return selectedUserName_;
    if (!fromCombo.isEmpty()) return fromCombo;
    return QString();
}

QString DiaryMainWindow::buildCommentsHtml(const DiaryEntry& entry) const {
    if (entry.comments.empty()) return QString();

    const QString voter = currentVoterName();
    const std::string voterStd = voter.toStdString();
    const auto threads = buildCommentThreads(entry.comments);
    const int topCount = static_cast<int>(threads.size());

    QString html = QString(
                       "<p style='margin-top:18px;margin-bottom:4px;font-size:14px;font-weight:bold;"
                       "color:#0f172a;'>💬 真实游客评价与避坑点评（%1 条主评 · %2 条回复）</p>"
                       "<p style='margin-top:0;margin-bottom:10px;font-size:11.5px;color:#64748b;'>"
                       "点 👍 / 👎 表态，点「回复」可以追问细节</p>")
                       .arg(topCount)
                       .arg(static_cast<int>(entry.comments.size()) - topCount);

    auto renderComment = [&](const DiaryComment& c, bool isReply) {
        const QString authorQt = QString::fromStdString(c.author);
        const QString customAvatar =
            (session_ != nullptr && c.authorUid > 0) ? session_->avatarPathFor(c.authorUid) : QString();
        const int avSize = isReply ? 18 : 22;
        const QString avImg = QStringLiteral(
                                  "<img src='%1' width='%2' height='%2' style='vertical-align:middle;'/>&nbsp;")
                                  .arg(makeAvatarDataUri(authorQt, customAvatar, avSize))
                                  .arg(avSize);
        const QString ipBadge = formatIpBadge(c.ipLocation).toHtmlEscaped();

        const QString contentQt = QString::fromStdString(c.content);
        const bool isHidden = (contentQt == QStringLiteral("[该评论因违规已被管理员屏蔽]"));
        if (isHidden) {
            return QString(
                       "<table width='100%%' cellspacing='0' cellpadding='%1' bgcolor='#fef2f2'"
                       " style='border:1px dashed #fca5a5;margin-bottom:7px;'>"
                       "<tr><td>"
                       "%2<span style='font-weight:bold;color:#64748b;'>%3</span> "
                       "<span style='font-size:11px;color:#94a3b8;'>· %4 · %5</span><br/>"
                       "<span style='font-size:12.5px;color:#b91c1c;font-style:italic;'>"
                       "🚫 该评论因违规已被管理员屏蔽</span>"
                       "</td></tr></table>")
                .arg(isReply ? "7" : "9")
                .arg(avImg)
                .arg(authorQt.toHtmlEscaped())
                .arg(QString::fromStdString(c.date).toHtmlEscaped())
                .arg(ipBadge);
        }

        const int mine = commentReactionOf(c, voterStd);
        const QString ratingHtml = isReply
                                       ? QString()
                                       : QStringLiteral(
                                             "<span style='color:#d97706;font-weight:bold;'>★ %1</span> ")
                                             .arg(QString::number(c.rating, 'f', 1));
        QString block = QString(
                            "<table width='100%%' cellspacing='0' cellpadding='%1' bgcolor='%2'"
                            " style='border:1px solid #e2e8f0;margin-bottom:7px;'>"
                            "<tr><td>"
                            "%10<span style='font-weight:bold;color:#1e3a8a;'>%3</span> %4"
                            "<span style='font-size:11px;color:#64748b;'>· %5 · %6 · %11</span><br/>"
                            "<span style='font-size:%7px;color:#334155;line-height:1.6;'>%8</span><br/>"
                            "%9")
                            .arg(isReply ? "7" : "9")
                            .arg(isReply ? "#f8fafc" : "#ffffff")
                            .arg(authorQt.toHtmlEscaped())
                            .arg(ratingHtml)
                            .arg(QString::fromStdString(c.source).toHtmlEscaped())
                            .arg(QString::fromStdString(c.date).toHtmlEscaped())
                            .arg(isReply ? "12.5" : "13")
                            .arg(QString::fromStdString(c.content).toHtmlEscaped())
                            .arg(QStringLiteral("<span style='font-size:0;'> </span>"))
                            .arg(avImg)
                            .arg(ipBadge);

        // 操作行：赞 / 踩 / 回复（href 由 comment_action.h 生成，别在这里手写格式）
        QString actions = commentPill(commentHref(CommentAction::Like, c.id),
                                      QStringLiteral("👍 %1").arg(c.likes), mine == 1,
                                      "#dbeafe", "#1d4ed8");
        actions += QStringLiteral("&nbsp;");
        actions += commentPill(commentHref(CommentAction::Dislike, c.id),
                               QStringLiteral("👎 %1").arg(c.dislikes), mine == -1,
                               "#fee2e2", "#b91c1c");
        actions += QStringLiteral("&nbsp;");
        // 回复回复时，挂到同一个主评下面（只做一层楼，不再无限缩进），
        // 由 setReplyTarget 把目标改回主评 id 并带上 @被回复人。
        actions += commentPill(commentHref(CommentAction::Reply, c.id),
                               QStringLiteral("回复"), false, "#e0f2fe", "#0369a1");

        block += QStringLiteral("<table cellspacing='0' cellpadding='0'><tr><td>%1</td></tr></table>")
                     .arg(actions);
        block += QStringLiteral("</td></tr></table>");
        return block;
    };

    for (const auto& t : threads) {
        html += renderComment(t.root, false);
        if (t.replies.empty()) continue;
        // 楼中楼：左侧留一道竖线，视觉上挂在主评下面，不用再缩进太多
        QString replies;
        for (const auto& r : t.replies) {
            replies += renderComment(r, true);
        }
        html += QStringLiteral(
                    "<table width='100%' cellspacing='0' cellpadding='0'><tr>"
                    "<td width='26'></td>"
                    "<td style='border-left:2px solid #cbd5e1;padding-left:8px;'>%1</td>"
                    "</tr></table>")
                    .arg(replies);
    }
    return html;
}

void DiaryMainWindow::refreshDetailKeepingScroll() {
    if (selectedDiaryId_ < 0) return;
    const DiaryEntry* latest = diaryService_.getById(selectedDiaryId_);
    if (latest == nullptr) return;
    if (detailBrowser_ == nullptr) {
        showDiaryDetail(*latest);
        return;
    }
    // setHtml 会把文档重置到顶部；点赞后视线被拽回开头是不能接受的，
    // 所以记住滚动值，等文档重新排版完再恢复。
    const int scroll = detailBrowser_->verticalScrollBar()->value();
    showDiaryDetail(*latest);
    QTimer::singleShot(0, this, [this, scroll]() {
        if (detailBrowser_ != nullptr) detailBrowser_->verticalScrollBar()->setValue(scroll);
    });
}

void DiaryMainWindow::setReplyTarget(int commentId, const QString& authorName) {
    replyTargetId_ = commentId;
    replyTargetAuthor_ = authorName;
    updateReplyBar();
}

void DiaryMainWindow::updateReplyBar() {
    if (replyBar_ == nullptr || replyLabel_ == nullptr) return;
    const bool replying = replyTargetId_ != 0;
    replyBar_->setVisible(replying);
    if (replying) {
        replyLabel_->setText(QStringLiteral("正在回复 @%1").arg(replyTargetAuthor_));
        if (commentInput_ != nullptr) {
            commentInput_->setPlaceholderText(
                QStringLiteral("回复 @%1：补充你的追问或实测反馈…").arg(replyTargetAuthor_));
            commentInput_->setFocus();
        }
    } else if (commentInput_ != nullptr) {
        commentInput_->setPlaceholderText(
            QStringLiteral("写下你的真实游览评价或避坑建议（可选）..."));
    }
}

void DiaryMainWindow::onCancelReply() {
    setReplyTarget(0, QString());
}

void DiaryMainWindow::onCommentAnchorClicked(const QUrl& url) {
    if (selectedDiaryId_ < 0) return;
    // href 的形状由 comment_action.h 统一定义，这里只取解析结果。
    // 历史坑：以前按「固定三段 + 第二段转数字」解析，结果 reply:7 被 size<3 挡掉、
    // react:like:7 的 "like".toInt() 得 0 又被当成非法票型 return，两处都无声退出，
    // 现象就是点赞和回复「点了完全没反应」。
    const CommentAction act = parseCommentHref(url.toString());
    if (act.kind == CommentAction::None) return;
    const int commentId = act.commentId;

    const DiaryEntry* entry = diaryService_.getById(selectedDiaryId_);
    if (entry == nullptr) return;
    const DiaryComment* target = nullptr;
    for (const auto& c : entry->comments) {
        if (c.id == commentId) {
            target = &c;
            break;
        }
    }
    if (target == nullptr) return;

    if (act.kind == CommentAction::Reply) {
        // 回复一条回复时，仍挂到它所属的主评上（只做一层楼），并注明回复谁
        const int rootId = target->parentId != 0 ? target->parentId : target->id;
        QString who = QString::fromStdString(target->author);
        if (target->parentId != 0) {
            for (const auto& c : entry->comments) {
                if (c.id == target->parentId) {
                    who = QStringLiteral("%1 › %2")
                              .arg(QString::fromStdString(c.author), who);
                    break;
                }
            }
        }
        setReplyTarget(rootId, who);
        return;
    }

    const int kind = act.kind == CommentAction::Like ? 1 : -1;

    const QString voter = currentVoterName();
    if (voter.isEmpty()) {
        QMessageBox::information(this, "需要身份", "请先在顶部选择或登录一个账号再点赞。");
        return;
    }
    if (remoteReady_) {
        // 服务器模式下投票是共享数据，必须落到服务端；
        // 先确保会话有效，失败就提示，绝不本地改完假装成功。
        QString name = voter;
        if (!ensureServerSession(&name)) {
            QMessageBox::information(this, "需要登录", "点赞需要先登录服务器账号。");
            return;
        }
        auto* store = activeRemote();
        int likes = 0, dislikes = 0, mine = 0;
        QString err;
        if (store == nullptr ||
            !store->reactComment(selectedDiaryId_, commentId, kind, &likes, &dislikes, &mine,
                                 &err)) {
            QMessageBox::warning(this, "点赞失败", err.isEmpty() ? "服务器未响应" : err);
            return;
        }
        // 把服务端权威计数写回本地对象，界面直接照着渲染
        if (DiaryEntry* mutableEntry = const_cast<DiaryEntry*>(diaryService_.getById(selectedDiaryId_))) {
            for (auto& c : mutableEntry->comments) {
                if (c.id != commentId) continue;
                c.likes = likes;
                c.dislikes = dislikes;
                c.likedBy.clear();
                c.dislikedBy.clear();
                if (mine == 1) c.likedBy.push_back(name.toStdString());
                if (mine == -1) c.dislikedBy.push_back(name.toStdString());
                break;
            }
        }
    } else {
        if (!diaryService_.reactToComment(selectedDiaryId_, commentId, voter.toStdString(), kind)) {
            return;
        }
        saveRepository();
    }
    refreshDetailKeepingScroll();
}

namespace {

std::vector<std::string> splitTags(const QString& raw) {
    std::vector<std::string> tags;
    QString normalized = raw;
    normalized.replace("，", ",").replace(" ", ",");
    for (const QString& part : normalized.split(',', Qt::SkipEmptyParts)) {
        QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            tags.push_back(trimmed.toStdString());
        }
    }
    return tags;
}

QString makeCleanExcerpt(const std::string& content, int maxChars = 48) {
    QString s = QString::fromStdString(content);
    s.remove(QStringLiteral("**"));
    s.replace('\n', ' ');
    s = s.simplified();
    if (s.size() > maxChars) {
        return s.left(maxChars) + QStringLiteral("…");
    }
    return s;
}

QString formatArticleBodyHtml(const std::string& rawContent) {
    QString html = QString::fromStdString(rawContent).toHtmlEscaped();
    static const QRegularExpression kBoldRe(QStringLiteral("\\*\\*(.+?)\\*\\*"));
    html.replace(kBoldRe, QStringLiteral("<b style='color:#0f172a;'>\\1</b>"));
    html.replace(QStringLiteral("\n"), QStringLiteral("<br/>"));
    return html;
}

bool matchesDiaryCategory(const DiaryEntry& e, const QString& cat) {
    if (cat.isEmpty() || cat == QStringLiteral("全部")) return true;

    QString hay = QString::fromStdString(e.destination + " " + e.title);
    for (const auto& t : e.tags) {
        hay += QLatin1Char(' ') + QString::fromStdString(t);
    }

    auto hasAny = [&](std::initializer_list<const char*> kws) {
        for (const char* kw : kws) {
            if (hay.contains(QString::fromUtf8(kw))) return true;
        }
        return false;
    };

    if (cat == QStringLiteral("历史古建")) {
        return hasAny({"故宫", "颐和园", "兵马俑", "长城", "慕田峪", "平遥", "拉萨", "布达拉宫",
                       "敦煌", "莫高窟", "南京", "历史", "古建", "遗产", "博物馆"});
    }
    if (cat == QStringLiteral("自然山水")) {
        return hasAny({"黄山", "九寨沟", "张家界", "西湖", "漓江", "桂林", "大理", "洱海",
                       "长白山", "云海", "山水", "自然", "徒步", "峡谷"});
    }
    if (cat == QStringLiteral("古镇水乡")) {
        return hasAny({"乌镇", "丽江", "苏州", "平遥", "水乡", "古镇", "园林", "江南"});
    }
    if (cat == QStringLiteral("都市美食")) {
        return hasAny({"成都", "重庆", "上海", "长沙", "香港", "哈尔滨", "武汉",
                       "美食", "火锅", "夜景", "都市", "赛博", "冰雪", "小吃"});
    }
    if (cat == QStringLiteral("海滨海岛")) {
        return hasAny({"鼓浪屿", "三亚", "青岛", "厦门", "香港", "海岛", "海滨", "沙滩", "看海"});
    }
    if (cat == QStringLiteral("名校巡礼")) {
        return hasAny({"北京邮电大学", "清华大学", "北京大学", "武汉大学", "厦门大学", "复旦", "校园", "高校"});
    }
    return true;
}

QFrame* buildDiaryFeedCard(const DiaryEntry& e, bool selected, const QString& customAvatar = QString()) {
    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("DiaryCard"));
    card->setProperty("selected", selected);
    card->setCursor(Qt::PointingHandCursor);
    card->setStyleSheet(QStringLiteral(R"(
        QFrame#DiaryCard {
            background: #ffffff;
            border: 1px solid #e2e8f0;
            border-radius: 11px;
        }
        QFrame#DiaryCard:hover {
            background: #f8fbff;
            border: 1px solid #93c5fd;
        }
        QFrame#DiaryCard[selected="true"] {
            background: #eff6ff;
            border: 1.5px solid #2563eb;
            border-left: 4px solid #2563eb;
        }
    )"));

    auto* vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(13, 10, 13, 10);
    vbox->setSpacing(6);

    // Row 1: 目的地徽章 + 评分 & 热度
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    auto* destBadge = new QLabel(QStringLiteral("📍 ") + QString::fromStdString(e.destination), card);
    destBadge->setStyleSheet(QStringLiteral(
        "background:#dbeafe; color:#1d4ed8; padding:2px 8px; border-radius:8px;"
        "font-size:11px; font-weight:700; border:none;"));
    topRow->addWidget(destBadge);

    if (!e.tags.empty()) {
        auto* tagLbl = new QLabel(QStringLiteral("#") + QString::fromStdString(e.tags.front()), card);
        tagLbl->setStyleSheet(QStringLiteral(
            "background:#f1f5f9; color:#475569; padding:2px 7px; border-radius:8px;"
            "font-size:10.5px; font-weight:600; border:none;"));
        topRow->addWidget(tagLbl);
    }

    topRow->addStretch(1);

    auto* ratingLbl = new QLabel(QStringLiteral("★ %1").arg(e.averageRating(), 0, 'f', 2), card);
    ratingLbl->setStyleSheet(QStringLiteral(
        "color:#d97706; font-size:12px; font-weight:800; background:transparent; border:none;"));
    topRow->addWidget(ratingLbl);

    auto* viewsLbl = new QLabel(QStringLiteral("🔥 %1").arg(e.views), card);
    viewsLbl->setObjectName(QStringLiteral("CardViewsLbl"));
    viewsLbl->setStyleSheet(QStringLiteral(
        "color:#64748b; font-size:11.5px; font-weight:600; background:transparent; border:none;"));
    topRow->addWidget(viewsLbl);
    vbox->addLayout(topRow);

    // Row 2: 完整标题（自动换行，充足行高绝不裁切）
    const QString titleStr = QString::fromStdString(e.title);
    auto* titleLbl = new QLabel(titleStr, card);
    titleLbl->setWordWrap(true);
    titleLbl->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    titleLbl->setStyleSheet(QStringLiteral(
        "color:#0f172a; font-size:13.5px; font-weight:800; background:transparent; border:none;"));
    vbox->addWidget(titleLbl);

    // Row 3: 单行清爽摘要（精选字数绝不右截断）
    auto* excerptLbl = new QLabel(makeCleanExcerpt(e.content, 30), card);
    excerptLbl->setStyleSheet(QStringLiteral(
        "color:#64748b; font-size:11.5px; background:transparent; border:none;"));
    vbox->addWidget(excerptLbl);

    // Row 4: 作者头像 + 作者名 + IP属地 + 实评数 + 无损压缩徽标
    auto* metaRow = new QHBoxLayout();
    metaRow->setSpacing(6);
    const QString authorQt = QString::fromStdString(e.authorName);
    auto* avatarLbl = new QLabel(card);
    avatarLbl->setFixedSize(20, 20);
    avatarLbl->setPixmap(makeCircularAvatarPixmap(authorQt, customAvatar, 20));
    avatarLbl->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    metaRow->addWidget(avatarLbl);

    auto* authorLbl = new QLabel(QStringLiteral("%1  ·  %2  ·  💬 %3")
                                     .arg(authorQt, formatIpBadge(e.ipLocation))
                                     .arg(e.comments.size()),
                                 card);
    authorLbl->setStyleSheet(QStringLiteral(
        "color:#64748b; font-size:11px; font-weight:600; background:transparent; border:none;"));
    metaRow->addWidget(authorLbl);
    metaRow->addStretch(1);

    const double ratio = e.compressionRatio();
    const QString compTxt = (ratio < 0.99)
                                ? QStringLiteral("%1 · 省%2%")
                                      .arg(QString::fromStdString(compressionAlgoName(e.compressionAlgo)))
                                      .arg(static_cast<int>((1.0 - ratio) * 100.0 + 0.5))
                                : QStringLiteral("%1 无损")
                                      .arg(QString::fromStdString(compressionAlgoName(e.compressionAlgo)));
    auto* compLbl = new QLabel(compTxt, card);
    compLbl->setStyleSheet(QStringLiteral(
        "color:#6d28d9; background:#f5f3ff; padding:1px 8px; border-radius:7px;"
        "font-size:10.5px; font-weight:600; border:none;"));
    metaRow->addWidget(compLbl);
    vbox->addLayout(metaRow);

    return card;
}

}  // namespace

DiaryMainWindow::DiaryMainWindow(QWidget* parent) : QMainWindow(parent) {
    // 富文本内联样式不受 QSS 换算器覆盖，主题切换后要重新渲染
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this,
            &DiaryMainWindow::applyTheme);

    QDir().mkpath("data");
    storagePath_ = "data/diaries.tdat";

    // 服务器优先：连得上就以服务器上的日记为准；连不上则回退本地 TDAT 归档。
    QString probeError;
    remoteReady_ = remote_.probe(&probeError);
    if (remoteReady_) {
        loadDiariesFromServer();
    }

    if (!remoteReady_) {
        // 离线：读本地归档；读不到就铺示范数据（与原行为完全一致）
        if (!diaryService_.loadFromFile(storagePath_)) {
            diaryService_.seedSampleData();
            diaryService_.saveToFile(storagePath_, CompressionAlgo::Huffman);
        }
        remoteStatus_ = QStringLiteral("本地归档存储（服务器不可用：%1）").arg(probeError);
    } else if (diaryService_.count() == 0) {
        // 服务器可用但库是空的：把本地已有日记（或示范数据）迁移上去，
        // 让服务器成为唯一数据源，之后换机器也能看到同一批游记。
        // 注意：本地归档可能是「合法但为空」的文件，这种情况同样要铺种子数据。
        if (!diaryService_.loadFromFile(storagePath_) || diaryService_.count() == 0) {
            diaryService_.seedSampleData();
        }
        // 迁移走 /api/diaries/import（服务端单次批量写，不走逐篇鉴权路径）
        int uploaded = 0;
        QString pushError;
        if (!remote_.importDiaries(diaryService_.getAllDiaries(), &uploaded, &pushError)) {
            remoteStatus_ = QStringLiteral("本地游记迁移服务器失败：%1").arg(pushError);
        }
        loadDiariesFromServer();
        remoteStatus_ = QStringLiteral("服务器存储 · %1（已迁移 %2 篇本地游记）")
                            .arg(remote_.config().baseUrl)
                            .arg(uploaded);
    }

    setupUi();
    onRefreshRecommend();
    refreshAigcDiarySelector();

    // 启动轻量级异步实时同步心跳（2.5 秒检查一次 /api/sync/version）：
    // 管理员在桌面管理后台或 Web 后台删除/屏蔽评论，或其他用户发表评论/点赞后，
    // 本页无需重启或切换页面即可原地实时刷新评论状态。
    syncNam_ = new QNetworkAccessManager(this);
    liveSyncTimer_ = new QTimer(this);
    liveSyncTimer_->setInterval(2500);
    connect(liveSyncTimer_, &QTimer::timeout, this, &DiaryMainWindow::pollLiveSync);
    liveSyncTimer_->start();
}

travel::net::RemoteStore* DiaryMainWindow::activeRemote() {
    if (session_ != nullptr && session_->remoteStore() != nullptr) {
        return session_->remoteStore();
    }
    return &remote_;
}

const travel::net::RemoteStore* DiaryMainWindow::activeRemote() const {
    if (session_ != nullptr && session_->remoteStore() != nullptr) {
        return session_->remoteStore();
    }
    return &remote_;
}

void DiaryMainWindow::setUserSession(UserSession* session) {
    session_ = session;
    auto activateRemote = [this]() {
        if (remoteReady_ || session_ == nullptr || !session_->isRemoteBacked()) return;
        auto* store = activeRemote();
        if (store == nullptr) return;
        remoteReady_ = true;
        int remoteUsers = 0, remoteDiaries = 0;
        if (store->stats(&remoteUsers, &remoteDiaries) && remoteDiaries == 0 &&
            diaryService_.count() > 0) {
            int uploaded = 0;
            QString pushErr;
            store->importDiaries(diaryService_.getAllDiaries(), &uploaded, &pushErr);
        }
        loadDiariesFromServer();
        onRefreshRecommend();
        refreshAigcDiarySelector();
        if (statusBadge_ != nullptr) {
            statusBadge_->setStyleSheet(
                "background:#dcfce7; color:#166534; padding:5px 12px; border-radius:12px;"
                "font-weight:700; font-size:12px;");
            statusBadge_->setToolTip(remoteStatus_);
        }
    };

    if (session_ != nullptr) {
        connect(session_, &UserSession::currentUserChanged, this,
                [this](int) { syncSessionIdentity(); });
        connect(session_, &UserSession::profileChanged, this,
                [this](int) { syncSessionIdentity(); });
        connect(session_, &UserSession::remoteBackendChanged, this,
                [activateRemote](bool connected, const QString&) {
                    if (connected) activateRemote();
                });
        activateRemote();
    }
    syncSessionIdentity();
}

void DiaryMainWindow::syncSessionIdentity() {
    if (session_ == nullptr) return;
    const ts::UserRecord* me = session_->currentUser();
    if (me != nullptr) {
        selectedUserId_ = me->uid;
        selectedUserName_ = QString::fromStdString(me->name);
        if (auto* store = activeRemote()) {
            // 投票名单要跟界面用同一个身份字符串，否则「我赞过」永远算不出来
            store->setViewerName(selectedUserName_);
            if (!store->tokenFor(me->uid).isEmpty()) {
                store->setSessionUid(me->uid);
            }
        }
        if (userCombo_ != nullptr) {
            const QString label = QStringLiteral("%1 (uid=%2)").arg(selectedUserName_).arg(me->uid);
            int idx = userCombo_->findText(label);
            if (idx < 0) {
                userCombo_->insertItem(0, label);
                idx = 0;
            }
            userCombo_->setCurrentIndex(idx);
        }
        if (interestInput_ != nullptr && me->interestTags.size() > 0) {
            QStringList tags;
            for (int i = 0; i < me->interestTags.size(); ++i) {
                tags << QString::fromStdString(me->interestTags[i]);
            }
            interestInput_->setText(tags.join(QStringLiteral(",")));
        }
        // 换身份后「我投过什么票」全变了，用新身份重新拉一次；
        // 不刷新的话已点赞的评论仍显示未投票，用户会以为自己那一票丢了。
        if (remoteReady_ && fetchedViewerUid_ != me->uid &&
            (activeRemote() == nullptr || !activeRemote()->tokenFor(me->uid).isEmpty())) {
            fetchedViewerUid_ = me->uid;
            loadDiariesFromServer();
            onRefreshRecommend();
            refreshAigcDiarySelector();
        }
    } else {
        selectedUserId_ = -1;
        selectedUserName_.clear();
    }
}

// 写操作需要服务器会话：优先复用全局 UserSession 令牌，未登录时再弹一次登录框。
bool DiaryMainWindow::ensureServerSession(QString* outName) {
    if (!remoteReady_) {
        if (outName != nullptr) {
            *outName = userCombo_ != nullptr
                           ? userCombo_->currentText().section(' ', 0, 0)
                           : QStringLiteral("游客");
        }
        return true;  // 离线模式不需要会话，照旧写本地归档
    }
    auto* store = activeRemote();
    if (session_ != nullptr && session_->isLoggedIn()) {
        if (const ts::UserRecord* me = session_->currentUser()) {
            if (store != nullptr && !store->tokenFor(me->uid).isEmpty()) {
                store->setSessionUid(me->uid);
                selectedUserId_ = me->uid;
                selectedUserName_ = QString::fromStdString(me->name);
                store->setViewerName(selectedUserName_);
                if (outName != nullptr) *outName = selectedUserName_;
                return true;
            }
        }
    }
    if (selectedUserId_ > 0 && store != nullptr && !store->tokenFor(selectedUserId_).isEmpty()) {
        store->setSessionUid(selectedUserId_);
        if (outName != nullptr) *outName = selectedUserName_;
        return true;
    }

    bool ok = false;
    const QString name = QInputDialog::getText(this, "登录服务器", "用户名：",
                                               QLineEdit::Normal, selectedUserName_, &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) return false;
    const QString password = QInputDialog::getText(this, "登录服务器", "密码：",
                                                   QLineEdit::Password, QString(), &ok);
    if (!ok) return false;

    if (session_ != nullptr && session_->isRemoteBacked()) {
        QString error;
        if (!session_->login(name, password, &error)) {
            QMessageBox::warning(this, "登录失败", error);
            return false;
        }
        syncSessionIdentity();
        if (outName != nullptr) *outName = selectedUserName_;
        return true;
    }

    int uid = -1;
    QString error;
    if (store == nullptr || !store->login(name, password, &uid, &error)) {
        QMessageBox::warning(this, "登录失败", error);
        return false;
    }
    selectedUserId_ = uid;
    selectedUserName_ = name;
    if (outName != nullptr) *outName = name;
    return true;
}

void DiaryMainWindow::reloadDiaries() {
    if (!remoteReady_ && session_ != nullptr && session_->isRemoteBacked()) {
        remoteReady_ = true;
    }
    const int keepId = selectedDiaryId_;
    const int keepScroll = (detailBrowser_ != nullptr && detailBrowser_->verticalScrollBar() != nullptr)
                               ? detailBrowser_->verticalScrollBar()->value()
                               : 0;
    if (remoteReady_) {
        loadDiariesFromServer();
    }

    // 保留当前搜索词 / 分类，并在刷新后原地还原选中的游记与滚动位置
    if (unifiedSearchInput_ != nullptr && !unifiedSearchInput_->text().trimmed().isEmpty()) {
        onUnifiedSearch();
    } else {
        onRefreshRecommend();
    }
    refreshAigcDiarySelector();

    if (keepId >= 0) {
        for (int i = 0; i < static_cast<int>(currentDisplayed_.size()); ++i) {
            if (currentDisplayed_[static_cast<size_t>(i)].id == keepId) {
                const QSignalBlocker b(diaryFeedList_);
                diaryFeedList_->setCurrentRow(i);
                for (int r = 0; r < diaryFeedList_->count(); ++r) {
                    if (QWidget* w = diaryFeedList_->itemWidget(diaryFeedList_->item(r))) {
                        w->setProperty("selected", r == i);
                        w->style()->unpolish(w);
                        w->style()->polish(w);
                    }
                }
                selectedDiaryId_ = keepId;
                break;
            }
        }
        if (const DiaryEntry* latest = diaryService_.getById(keepId)) {
            showDiaryDetail(*latest);
            QTimer::singleShot(0, this, [this, keepScroll]() {
                if (detailBrowser_ != nullptr && detailBrowser_->verticalScrollBar() != nullptr) {
                    detailBrowser_->verticalScrollBar()->setValue(keepScroll);
                }
            });
        }
    }
}

void DiaryMainWindow::pollLiveSync() {
    if (syncProbeInFlight_ || syncNam_ == nullptr || !isVisible()) return;
    if (!remoteReady_ && session_ != nullptr && session_->isRemoteBacked()) {
        remoteReady_ = true;
    }
    if (!remoteReady_) return;
    auto* store = activeRemote();
    if (store == nullptr || !store->config().isConfigured()) return;

    syncProbeInFlight_ = true;
    QNetworkRequest req(QUrl(store->config().baseUrl + QStringLiteral("/api/sync/version")));
    req.setTransferTimeout(2000);
    QNetworkReply* reply = syncNam_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        syncProbeInFlight_ = false;
        const auto guard = std::unique_ptr<QNetworkReply, void (*)(QNetworkReply*)>(
            reply, [](QNetworkReply* r) { r->deleteLater(); });
        if (reply->error() != QNetworkReply::NoError) return;
        const QJsonObject obj = QJsonDocument::fromJson(reply->readAll()).object();
        const qint64 cRev = static_cast<qint64>(obj.value(QStringLiteral("commentsRev")).toDouble());
        const qint64 dRev = static_cast<qint64>(obj.value(QStringLiteral("diariesRev")).toDouble());
        if (cRev <= 0 && dRev <= 0) return;

        if (lastCommentsRev_ == 0 && lastDiariesRev_ == 0) {
            lastCommentsRev_ = cRev;
            lastDiariesRev_ = dRev;
            return;
        }
        if (cRev != lastCommentsRev_ || dRev != lastDiariesRev_) {
            lastCommentsRev_ = cRev;
            lastDiariesRev_ = dRev;
            reloadDiaries();
        }
    });
}

// 从服务器拉取全部日记并重建内存索引（tdat 归档不再作为主存储）
void DiaryMainWindow::loadDiariesFromServer() {
    auto* store = activeRemote();
    std::vector<DiaryEntry> entries;
    QString error;
    if (store == nullptr || !store->fetchDiaries(&entries, &error)) {
        remoteReady_ = false;
        remoteStatus_ = QStringLiteral("服务器读取失败，已回退本地归档：%1").arg(error);
        return;
    }
    diaryService_.clear();
    for (const DiaryEntry& entry : entries) {
        diaryService_.addDiary(entry);
    }
    remoteStatus_ = QStringLiteral("服务器存储 · %1（%2 篇）")
                        .arg(store->config().baseUrl)
                        .arg(entries.size());
    if (statusBadge_ != nullptr) {
        statusBadge_->setToolTip(remoteStatus_);
    }
}

// 单篇日记写回服务器（发布 / 评分 / 评论 / 浏览计数都走这里）
bool DiaryMainWindow::persistDiaryToServer(const DiaryEntry& entry, QString* outError) {
    if (!remoteReady_) return false;
    auto* store = activeRemote();
    int serverId = entry.id;
    QString error;
    if (store != nullptr && store->pushDiary(entry, &serverId, &error)) {
        // 服务器分配的新 id 若与本地不同，需要在服务端完成后再刷新一次视图
        if (serverId != entry.id) {
            loadDiariesFromServer();
        }
        return true;
    }
    remoteStatus_ = QStringLiteral("日记已存本地，但同步服务器失败：%1").arg(error);
    if (statusBadge_ != nullptr) statusBadge_->setToolTip(remoteStatus_);
    if (outError != nullptr) *outError = error;
    return false;
}

DiaryMainWindow::~DiaryMainWindow() {
#ifdef HAVE_QT_MULTIMEDIA
    if (aigcMediaPlayer_) {
        aigcMediaPlayer_->stop();
    }
#endif
    saveRepository();
}

void DiaryMainWindow::saveRepository() {
    // 本地 TDAT 归档始终写一份，作为离线回退（服务器模式下它不是主存储）。
    // 但不能用空库覆盖掉一份非空归档：服务器偶发不可用时那会是唯一的离线副本。
    if (diaryService_.count() == 0) return;
    diaryService_.saveToFile(storagePath_, CompressionAlgo::Huffman);
}

void DiaryMainWindow::setupUi() {
    setWindowTitle("个性化旅游系统 · 旅游日记社区与 AIGC 动画");
    resize(1220, 780);

    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(16, 10, 16, 10);
    rootLayout->setSpacing(8);

    // 顶部多用户状态栏（简洁紧凑）
    auto* topBar = new QHBoxLayout();
    auto* titleLabel = new QLabel("真实游记社区 · 无损压缩 · AIGC 旅游微电影");
    titleLabel->setStyleSheet("font-size: 17px; font-weight: 800; color: #0f172a;");
    topBar->addWidget(titleLabel);
    topBar->addStretch();

    topBar->addWidget(new QLabel("当前用户:"));
    userCombo_ = new QComboBox();
    userCombo_->setMinimumWidth(196);
    userCombo_->addItems({"RobyYoung (u02)", "陈烨翔 (u01)", "林晓晴 (u03)", "周子涵 (u04)", "赵明轩 (u05)"});
    topBar->addWidget(userCombo_);

    topBar->addWidget(new QLabel("兴趣:"));
    interestInput_ = new QLineEdit("摄影,历史,自然");
    interestInput_->setFixedWidth(135);
    topBar->addWidget(interestInput_);

    statusBadge_ = new QLabel(QString("📚 %1 篇真实游记").arg(diaryService_.count()));
    statusBadge_->setStyleSheet(
        "background:#ede9fe; color:#6d28d9; padding:5px 12px; border-radius:12px;"
        "font-weight:700; font-size:12px;");
    if (remoteReady_) {
        // 服务器模式用绿色徽标，让「数据来自服务器」在界面上可辨识
        statusBadge_->setStyleSheet(
            "background:#dcfce7; color:#166534; padding:5px 12px; border-radius:12px;"
            "font-weight:700; font-size:12px;");
        statusBadge_->setToolTip(remoteStatus_);
    } else {
        statusBadge_->setToolTip(remoteStatus_);
    }
    topBar->addWidget(statusBadge_);
    rootLayout->addLayout(topBar);

    mainTabs_ = new QTabWidget();
    mainTabs_->addTab(createCommunityTab(), "① 真实游记与游客评价");
    mainTabs_->addTab(createWriteTab(), "② 撰写游记与无损压缩");
    mainTabs_->addTab(createAigcTab(), "③ AIGC 旅游微电影 / 真视频");
    mainTabs_->addTab(createBenchmarkTab(), "④ 算法性能对比实验台");
    rootLayout->addWidget(mainTabs_, 1);

    setCentralWidget(central);
}

QWidget* DiaryMainWindow::createCommunityTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(6, 8, 6, 6);
    layout->setSpacing(8);

    // 1. 清爽单行主搜索栏（取代原先拥挤杂乱的 14 控件双行工程面板）
    auto* searchCard = new QFrame();
    searchCard->setObjectName(QStringLiteral("DiarySearchBar"));
    searchCard->setStyleSheet(QStringLiteral(
        "QFrame#DiarySearchBar { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }"));
    auto* searchVBox = new QVBoxLayout(searchCard);
    searchVBox->setContentsMargins(12, 9, 12, 9);
    searchVBox->setSpacing(8);

    auto* mainRow = new QHBoxLayout();
    mainRow->setSpacing(8);

    unifiedSearchInput_ = new QLineEdit();
    unifiedSearchInput_->setPlaceholderText("🔍 搜目的地、攻略标题或全文关键词（如：故宫 / 成都 / 西湖 / 樱花 摄影）...");
    unifiedSearchInput_->setClearButtonEnabled(true);
    unifiedSearchInput_->setMinimumHeight(34);
    connect(unifiedSearchInput_, &QLineEdit::returnPressed, this, &DiaryMainWindow::onUnifiedSearch);
    mainRow->addWidget(unifiedSearchInput_, 1);

    sortModeCombo_ = new QComboBox();
    sortModeCombo_->addItems({"热度最高", "评分最高", "兴趣推荐"});
    sortModeCombo_->setFixedWidth(134);
    sortModeCombo_->setMinimumHeight(34);
    connect(sortModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onRefreshRecommend(); });
    mainRow->addWidget(sortModeCombo_);

    auto* searchBtn = new QPushButton("搜索");
    searchBtn->setMinimumHeight(34);
    searchBtn->setCursor(Qt::PointingHandCursor);
    connect(searchBtn, &QPushButton::clicked, this, &DiaryMainWindow::onUnifiedSearch);
    mainRow->addWidget(searchBtn);

    auto* resetBtn = new QPushButton("重置");
    resetBtn->setProperty("role", "secondary");
    resetBtn->setMinimumHeight(34);
    resetBtn->setCursor(Qt::PointingHandCursor);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        unifiedSearchInput_->clear();
        activeCategory_ = QStringLiteral("全部");
        updateCategoryPillStyles();
        onRefreshRecommend();
    });
    mainRow->addWidget(resetBtn);

    advToggleBtn_ = new QPushButton("⚙ 高级算法检索");
    advToggleBtn_->setProperty("role", "secondary");
    advToggleBtn_->setCheckable(true);
    advToggleBtn_->setMinimumHeight(34);
    advToggleBtn_->setCursor(Qt::PointingHandCursor);
    mainRow->addWidget(advToggleBtn_);
    searchVBox->addLayout(mainRow);

    // 可折叠的高级算法检索抽屉（默认收起保持界面清爽，展开后完整支持课程所有自研索引算法！）
    advSearchDrawer_ = new QFrame();
    advSearchDrawer_->setObjectName(QStringLiteral("AdvSearchDrawer"));
    advSearchDrawer_->setStyleSheet(QStringLiteral(
        "QFrame#AdvSearchDrawer { background:#f8fafc; border:1px dashed #cbd5e1; border-radius:9px; }"));
    advSearchDrawer_->setVisible(false);
    auto* advLayout = new QVBoxLayout(advSearchDrawer_);
    advLayout->setContentsMargins(10, 8, 10, 8);
    advLayout->setSpacing(6);

    auto* advRow1 = new QHBoxLayout();
    advRow1->setSpacing(7);
    advRow1->addWidget(new QLabel("Top-K 数量:"));
    topKSpin_ = new QSpinBox();
    topKSpin_->setRange(1, 50);
    topKSpin_->setValue(30);
    topKSpin_->setFixedWidth(68);
    advRow1->addWidget(topKSpin_);

    auto* recBtn = new QPushButton("最小堆 Top-K 推荐");
    connect(recBtn, &QPushButton::clicked, this, &DiaryMainWindow::onRefreshRecommend);
    advRow1->addWidget(recBtn);

    advRow1->addSpacing(10);
    advRow1->addWidget(new QLabel("目的地桶查:"));
    destSearchInput_ = new QLineEdit();
    destSearchInput_->setPlaceholderText("如：成都 / 故宫博物院 / 杭州西湖");
    advRow1->addWidget(destSearchInput_, 1);
    auto* destBtn = new QPushButton("按目的地查");
    connect(destBtn, &QPushButton::clicked, this, &DiaryMainWindow::onSearchDestination);
    advRow1->addWidget(destBtn);
    advLayout->addLayout(advRow1);

    auto* advRow2 = new QHBoxLayout();
    advRow2->setSpacing(7);
    advRow2->addWidget(new QLabel("精确标题:"));
    exactTitleInput_ = new QLineEdit();
    exactTitleInput_->setPlaceholderText("输入完整游记标题");
    advRow2->addWidget(exactTitleInput_, 1);
    exactAlgoCombo_ = new QComboBox();
    exactAlgoCombo_->addItems({"HashTable O(1)", "SkipList O(log n)"});
    advRow2->addWidget(exactAlgoCombo_);
    auto* exactBtn = new QPushButton("精确查询");
    connect(exactBtn, &QPushButton::clicked, this, &DiaryMainWindow::onExactTitleSearch);
    advRow2->addWidget(exactBtn);

    advRow2->addSpacing(10);
    advRow2->addWidget(new QLabel("全文算法:"));
    fullTextInput_ = new QLineEdit();
    fullTextInput_->setPlaceholderText("多词空格分隔，如：银杏 摄影");
    advRow2->addWidget(fullTextInput_, 1);
    fullTextAlgoCombo_ = new QComboBox();
    fullTextAlgoCombo_->addItems({"倒排索引 (HashTable)", "KMP", "Boyer-Moore", "AC自动机"});
    advRow2->addWidget(fullTextAlgoCombo_);
    auto* ftBtn = new QPushButton("全文检索");
    connect(ftBtn, &QPushButton::clicked, this, &DiaryMainWindow::onFullTextSearch);
    advRow2->addWidget(ftBtn);
    advLayout->addLayout(advRow2);

    connect(advToggleBtn_, &QPushButton::toggled, advSearchDrawer_,
            [this](bool on) { travel::ui::motion::setExpanded(advSearchDrawer_, on); });
    searchVBox->addWidget(advSearchDrawer_);
    layout->addWidget(searchCard);

    // 2. 分类筛选胶囊栏 + 精简状态提示
    auto* pillRow = new QHBoxLayout();
    pillRow->setSpacing(7);
    const QStringList categories = {
        QStringLiteral("全部"),     QStringLiteral("历史古建"), QStringLiteral("自然山水"),
        QStringLiteral("古镇水乡"), QStringLiteral("都市美食"), QStringLiteral("海滨海岛"),
        QStringLiteral("名校巡礼")
    };
    categoryPills_.clear();
    for (const QString& cat : categories) {
        auto* pill = new QPushButton(cat);
        pill->setObjectName(QStringLiteral("CategoryPill"));
        pill->setProperty("catKey", cat);
        pill->setCursor(Qt::PointingHandCursor);
        pill->setFixedHeight(28);
        connect(pill, &QPushButton::clicked, this, [this, cat]() { onCategoryPillClicked(cat); });
        pillRow->addWidget(pill);
        categoryPills_.push_back(pill);
    }
    pillRow->addStretch(1);

    searchStatsLabel_ = new QLabel("共 30 篇精选游记 · 点击左侧卡片阅读全文");
    searchStatsLabel_->setStyleSheet("color:#64748b; font-size:12px; font-weight:600;");
    pillRow->addWidget(searchStatsLabel_);
    layout->addLayout(pillRow);
    updateCategoryPillStyles();

    // 3. 主内容双栏：左侧现代游记卡片流，右侧杂志式正文阅读与真实点评
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->setHandleWidth(6);

    diaryFeedList_ = new QListWidget();
    diaryFeedList_->setObjectName(QStringLiteral("DiaryFeed"));
    diaryFeedList_->setFrameShape(QFrame::NoFrame);
    diaryFeedList_->setSpacing(4);
    diaryFeedList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    diaryFeedList_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    diaryFeedList_->setStyleSheet(QStringLiteral(R"(
        QListWidget#DiaryFeed {
            background: transparent;
            border: none;
            outline: none;
        }
        QListWidget#DiaryFeed::item {
            background: transparent;
            border: none;
            padding: 2px 4px 2px 0px;
        }
        QListWidget#DiaryFeed::item:selected {
            background: transparent;
        }
    )"));
    connect(diaryFeedList_, &QListWidget::currentRowChanged, this, &DiaryMainWindow::onDiaryRowChanged);
    splitter->addWidget(diaryFeedList_);

    auto* rightPanel = new QWidget();
    auto* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(6, 0, 0, 0);
    rightLayout->setSpacing(8);

    detailBrowser_ = new QTextBrowser();
    detailBrowser_->setPlaceholderText("点击左侧任意旅游攻略卡片查看完整路线、避坑建议与真实游客评价...");
    detailBrowser_->setStyleSheet(QStringLiteral(
        "QTextBrowser { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; padding:6px; }"));
    // 评论区里的 👍/👎/回复 是带 href 的锚点。默认点锚点会当成外链处理
    // （要么弹浏览器，要么什么都不做），必须关掉 openLinks 自己接管。
    detailBrowser_->setOpenLinks(false);
    detailBrowser_->setOpenExternalLinks(false);
    connect(detailBrowser_, &QTextBrowser::anchorClicked, this,
            &DiaryMainWindow::onCommentAnchorClicked);
    rightLayout->addWidget(detailBrowser_, 1);

    // 回复模式提示条：平常完全隐藏，点「回复」才出现
    replyBar_ = new QWidget();
    auto* replyRow = new QHBoxLayout(replyBar_);
    replyRow->setContentsMargins(10, 4, 10, 4);
    replyRow->setSpacing(8);
    replyLabel_ = new QLabel();
    ThemeManager::instance().setSheet(
        replyLabel_, QStringLiteral("QLabel { color:#1d4ed8; font-size:12px; font-weight:600; }"));
    replyRow->addWidget(replyLabel_);
    replyRow->addStretch(1);
    replyCancelBtn_ = new QPushButton(QStringLiteral("取消回复"));
    replyCancelBtn_->setCursor(Qt::PointingHandCursor);
    // 走主题登记：这些 hex 会在深色模式下被换算，直接 setStyleSheet 不会
    ThemeManager::instance().setSheet(
        replyCancelBtn_,
        QStringLiteral("QPushButton { background:#f1f5f9; color:#475569; border:1px solid #e2e8f0;"
                       "border-radius:8px; padding:2px 10px; font-size:12px; }"
                       "QPushButton:hover { background:#e2e8f0; }"));
    connect(replyCancelBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onCancelReply);
    replyRow->addWidget(replyCancelBtn_);
    replyBar_->setVisible(false);
    rightLayout->addWidget(replyBar_);

    auto* rateBar = new QHBoxLayout();
    rateBar->setSpacing(7);
    commentInput_ = new QLineEdit();
    commentInput_->setPlaceholderText("写下你的真实游览评价或避坑建议（支持表情）...");
    commentInput_->setMinimumHeight(34);
    auto* commentEmojiBtn = createEmojiPickerButton(commentInput_, this, 34);
    rateBar->addWidget(commentEmojiBtn);
    rateBar->addWidget(commentInput_, 1);
    rateBar->addWidget(new QLabel("评分:"));
    rateSpin_ = new QDoubleSpinBox();
    rateSpin_->setRange(1.0, 5.0);
    rateSpin_->setSingleStep(0.5);
    rateSpin_->setValue(5.0);
    rateSpin_->setMinimumHeight(34);
    rateBar->addWidget(rateSpin_);
    auto* rateBtn = new QPushButton("发表评价");
    rateBtn->setMinimumHeight(34);
    rateBtn->setCursor(Qt::PointingHandCursor);
    connect(rateBtn, &QPushButton::clicked, this, &DiaryMainWindow::onSubmitRating);
    connect(commentInput_, &QLineEdit::returnPressed, this, &DiaryMainWindow::onSubmitRating);
    rateBar->addWidget(rateBtn);

    auto* toCinemaBtn = new QPushButton("🎬 拍成 AI 电影");
    toCinemaBtn->setProperty("role", "purple");
    toCinemaBtn->setMinimumHeight(34);
    toCinemaBtn->setCursor(Qt::PointingHandCursor);
    connect(toCinemaBtn, &QPushButton::clicked, this, [this]() {
        if (selectedDiaryId_ < 0 || !aigcDiaryCombo_ || !mainTabs_) return;
        for (int i = 0; i < aigcDiaryCombo_->count(); ++i) {
            if (aigcDiaryCombo_->itemData(i).toInt() == selectedDiaryId_) {
                aigcDiaryCombo_->setCurrentIndex(i);
                break;
            }
        }
        mainTabs_->setCurrentIndex(2);
        onGenerateAigc();
    });
    rateBar->addWidget(toCinemaBtn);
    rightLayout->addLayout(rateBar);

    splitter->addWidget(rightPanel);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 5);
    layout->addWidget(splitter, 1);

    return page;
}

QWidget* DiaryMainWindow::createWriteTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);

    auto* formBox = new QGroupBox("撰写旅游日记（支持文字、图片、视频路径记录与无损压缩存储）");
    auto* form = new QFormLayout(formBox);

    writeTitleInput_ = new QLineEdit();
    writeTitleInput_->setPlaceholderText("例如：北邮沙河校区春日骑行日记");
    form->addRow("日记标题:", writeTitleInput_);

    writeDestInput_ = new QLineEdit();
    writeDestInput_->setPlaceholderText("例如：北京邮电大学");
    form->addRow("旅游目的地:", writeDestInput_);

    writeTagsInput_ = new QLineEdit();
    writeTagsInput_->setPlaceholderText("多个标签用逗号分隔，例如：校园,骑行,摄影");
    form->addRow("兴趣标签:", writeTagsInput_);

    compressAlgoCombo_ = new QComboBox();
    compressAlgoCombo_->addItems({"Huffman 无损压缩", "LZ77 滑动窗口无损压缩"});
    form->addRow("持久化压缩算法:", compressAlgoCombo_);

    writeContentEdit_ = new QTextEdit();
    writeContentEdit_->setPlaceholderText("写下你的游览路线、风景感受、美食推荐...");
    writeContentEdit_->setMinimumHeight(180);
    form->addRow("日记正文:", writeContentEdit_);

    auto* mediaRow = new QHBoxLayout();
    auto* addImgBtn = new QPushButton("添加照片");
    auto* addVidBtn = new QPushButton("添加视频");
    connect(addImgBtn, &QPushButton::clicked, this, &DiaryMainWindow::onAddImage);
    connect(addVidBtn, &QPushButton::clicked, this, &DiaryMainWindow::onAddVideo);
    mediaRow->addWidget(addImgBtn);
    mediaRow->addWidget(addVidBtn);
    mediaRow->addStretch();
    form->addRow("多媒体附件:", mediaRow);

    mediaList_ = new QListWidget();
    mediaList_->setMaximumHeight(90);
    form->addRow("已添加媒体:", mediaList_);

    layout->addWidget(formBox);

    auto* actionRow = new QHBoxLayout();
    auto* previewBtn = new QPushButton("对比 Huffman vs LZ77 压缩效果");
    auto* publishBtn = new QPushButton("发布并无损压缩保存");
    connect(previewBtn, &QPushButton::clicked, this, &DiaryMainWindow::onPreviewCompression);
    connect(publishBtn, &QPushButton::clicked, this, &DiaryMainWindow::onPublishDiary);
    actionRow->addWidget(previewBtn);
    actionRow->addWidget(publishBtn);
    actionRow->addStretch();
    layout->addLayout(actionRow);

    compressionPreviewLabel_ = new QLabel("提示：点击“对比压缩效果”可实时查看两种自研无损压缩算法的字节数、压缩率与无损校验结果。");
    compressionPreviewLabel_->setWordWrap(true);
    compressionPreviewLabel_->setStyleSheet("background:#ffffff; border:1px solid #cbd5e1; border-radius:6px; padding:10px; color:#0f172a;");
    layout->addWidget(compressionPreviewLabel_);
    layout->addStretch();

    return page;
}

QWidget* DiaryMainWindow::createAigcTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setSpacing(8);

    auto* ctrlBox = new QGroupBox("AI 旅游电影与云端真视频引擎（支持 4 大云端真视频 MP4 + 30fps 2.5D 实景动态天气电影 · 自动识别接口）");
    auto* ctrlVBox = new QVBoxLayout(ctrlBox);
    ctrlVBox->setSpacing(7);

    // 第一行：选择游记 + 视觉画风 + 智能识别状态徽标
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(8);
    row1->addWidget(new QLabel("选择游记:"));
    aigcDiaryCombo_ = new QComboBox();
    row1->addWidget(aigcDiaryCombo_, 2);

    row1->addWidget(new QLabel("视觉画风:"));
    aigcStyleCombo_ = new QComboBox();
    aigcStyleCombo_->addItems({"新海诚/宫崎骏动画风", "电影胶片写实风", "中国水墨丹青风", "赛博朋克光影风"});
    row1->addWidget(aigcStyleCombo_, 1);

    aigcDetectBadge_ = new QLabel("✦ 30fps 2.5D 实景电影就绪");
    aigcDetectBadge_->setStyleSheet(
        "background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe; padding:4px 11px;"
        "border-radius:11px; font-size:11.5px; font-weight:700;");
    row1->addWidget(aigcDetectBadge_);
    ctrlVBox->addLayout(row1);

    // 第二行：视觉引擎（含 4 大云端真视频引擎）+ 模型选择 + 拉取模型 + 生成按钮
    auto* row2 = new QHBoxLayout();
    row2->setSpacing(8);
    row2->addWidget(new QLabel("动画引擎:"));
    aigcProviderCombo_ = new QComboBox();
    for (int p = 0; p <= static_cast<int>(AigcProvider::OpenAICompatible); ++p) {
        const auto prov = static_cast<AigcProvider>(p);
        aigcProviderCombo_->addItem(aigc::LlmClient::aigcProviderDisplayName(prov), p);
    }
    aigcProviderCombo_->setMinimumWidth(250);
    row2->addWidget(aigcProviderCombo_);

    row2->addWidget(new QLabel("大模型:"));
    aigcModelCombo_ = new QComboBox();
    aigcModelCombo_->setEditable(true);
    aigcModelCombo_->setMinimumWidth(205);
    row2->addWidget(aigcModelCombo_, 1);

    aigcPullModelsBtn_ = new QPushButton("拉取模型");
    aigcPullModelsBtn_->setProperty("role", "accent");
    aigcPullModelsBtn_->setCursor(Qt::PointingHandCursor);
    row2->addWidget(aigcPullModelsBtn_);

    generateBtn_ = new QPushButton("🎬 生成 AI 旅游电影");
    generateBtn_->setProperty("role", "purple");
    generateBtn_->setMinimumHeight(34);
    generateBtn_->setCursor(Qt::PointingHandCursor);
    connect(generateBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onGenerateAigc);
    row2->addWidget(generateBtn_);
    ctrlVBox->addLayout(row2);

    // 第三行：接口地址 + API Key（自动智能识别云端真视频 / 生图平台）
    auto* row3 = new QHBoxLayout();
    row3->setSpacing(8);
    row3->addWidget(new QLabel("接口地址:"));
    aigcBaseUrlInput_ = new QLineEdit();
    aigcBaseUrlInput_->setPlaceholderText("留空使用官方默认地址；粘贴中转 Base URL 将自动识别引擎");
    row3->addWidget(aigcBaseUrlInput_, 2);

    row3->addWidget(new QLabel("API Key:"));
    aigcApiKeyInput_ = new QLineEdit();
    aigcApiKeyInput_->setEchoMode(QLineEdit::Password);
    aigcApiKeyInput_->setPlaceholderText("免Key模式留空；填智谱 Key 可免费生成 CogVideoX 真视频 MP4，支持通义万相/硅基流动/豆包/Gemini");
    row3->addWidget(aigcApiKeyInput_, 2);

    auto* showAigcKeyChk = new QCheckBox("显示");
    connect(showAigcKeyChk, &QCheckBox::toggled, this, [this](bool on) {
        aigcApiKeyInput_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    row3->addWidget(showAigcKeyChk);
    ctrlVBox->addLayout(row3);

    auto refreshModelsForProvider = [this](AigcProvider prov) {
        aigcModelCombo_->clear();
        aigcModelCombo_->addItems(aigc::LlmClient::presetAigcModels(prov));
        // 若接口地址框中是另一家平台的官方默认地址（例如从 Gemini 切到智谱），自动清空以使用新平台官方默认端点！
        if (aigc::LlmClient::isOfficialDefaultBaseUrl(aigcBaseUrlInput_->text())) {
            const QSignalBlocker ub(aigcBaseUrlInput_);
            aigcBaseUrlInput_->clear();
        }
        aigcBaseUrlInput_->setPlaceholderText(
            QString("留空默认 %1（仅中转/代理时填写）").arg(aigc::LlmClient::defaultAigcBaseUrl(prov)));
    };

    connect(aigcProviderCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, refreshModelsForProvider](int) {
                const auto prov = static_cast<AigcProvider>(aigcProviderCombo_->currentData().toInt());
                refreshModelsForProvider(prov);
            });

    auto runSmartDetect = [this, refreshModelsForProvider]() {
        AigcProvider detected = AigcProvider::PollinationsFreeAI;
        QString reason;
        if (aigc::LlmClient::detectAigcProvider(aigcApiKeyInput_->text(), aigcBaseUrlInput_->text(), &detected, &reason)) {
            const int idx = aigcProviderCombo_->findData(static_cast<int>(detected));
            if (idx >= 0 && aigcProviderCombo_->currentIndex() != idx) {
                const QSignalBlocker blocker(aigcProviderCombo_);
                aigcProviderCombo_->setCurrentIndex(idx);
                refreshModelsForProvider(detected);
            }
            const bool isFree = (detected == AigcProvider::PollinationsFreeAI);
            aigcDetectBadge_->setText(QString("✦ ") + reason);
            aigcDetectBadge_->setStyleSheet(
                isFree ? "background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe; padding:4px 11px; border-radius:11px; font-size:11.5px; font-weight:700;"
                       : "background:#ecfdf5; color:#047857; border:1px solid #6ee7b7; padding:4px 11px; border-radius:11px; font-size:11.5px; font-weight:700;");
        }
    };
    connect(aigcApiKeyInput_, &QLineEdit::textChanged, this, runSmartDetect);
    connect(aigcBaseUrlInput_, &QLineEdit::editingFinished, this, runSmartDetect);

    connect(aigcPullModelsBtn_, &QPushButton::clicked, this, [this]() {
        const auto prov = static_cast<AigcProvider>(aigcProviderCombo_->currentData().toInt());
        aigcPullModelsBtn_->setEnabled(false);
        aigcProviderLabel_->setStyleSheet("color:#2563eb; font-weight:600;");
        aigcProviderLabel_->setText("正在测试视觉接口连通性并拉取可用大模型列表...");
        QCoreApplication::processEvents();

        const auto res = aigc::LlmClient::listAigcModels(prov, aigcBaseUrlInput_->text(), aigcApiKeyInput_->text());
        aigcPullModelsBtn_->setEnabled(true);
        if (!res.models.isEmpty()) {
            const QString prev = aigcModelCombo_->currentText().trimmed();
            aigcModelCombo_->clear();
            aigcModelCombo_->addItems(res.models);
            if (!prev.isEmpty() && res.models.contains(prev)) aigcModelCombo_->setCurrentText(prev);
        }
        if (res.ok) {
            aigcProviderLabel_->setStyleSheet("color:#059669; font-weight:700;");
            aigcProviderLabel_->setText("✔ " + res.message);
        } else {
            aigcProviderLabel_->setStyleSheet("color:#b45309; font-weight:600;");
            aigcProviderLabel_->setText("提示：" + res.message);
        }
    });

    refreshModelsForProvider(AigcProvider::PollinationsFreeAI);
    syncAigcConfigFromSaved();

    auto* statusRow = new QHBoxLayout();
    aigcProviderLabel_ = new QLabel(
        "就绪：免Key模式使用 30fps 2.5D 实景动态天气电影；填智谱/通义万相/硅基流动/豆包 Key 可直出云端真 AI 视频 MP4 并在下方影院循环播放。");
    aigcProviderLabel_->setStyleSheet("color:#334155; font-weight:600; font-size:12px;");
    aigcProviderLabel_->setWordWrap(true);
    aigcProviderLabel_->setMaximumHeight(42);
    aigcProviderLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    statusRow->addWidget(aigcProviderLabel_, 1);

    aigcProgressBar_ = new QProgressBar();
    aigcProgressBar_->setRange(0, 4);
    aigcProgressBar_->setValue(0);
    aigcProgressBar_->setFixedWidth(180);
    aigcProgressBar_->setVisible(false);
    statusRow->addWidget(aigcProgressBar_);
    ctrlVBox->addLayout(statusRow);

    layout->addWidget(ctrlBox);

    auto* contentRow = new QHBoxLayout();
    contentRow->setSpacing(12);

    // 左侧：内置影院级双模播放器（Page 0 = 30fps 2.5D 物理动效电影；Page 1 = 内置 Qt6 硬件解码真 MP4 影院）
    auto* leftCol = new QVBoxLayout();
    leftCol->setSpacing(8);

    aigcPlayerStack_ = new QStackedWidget();
    aigcPlayerStack_->setFixedSize(760, 428);
    aigcPlayerStack_->setStyleSheet(
        "QStackedWidget { background:#050810; border-radius:12px; border:2px solid #1e293b; }");
    applyCardShadow(aigcPlayerStack_, 22, 5, 28);

    aigcCanvasLabel_ = new QLabel(
        "🎬 点击上方「生成 AI 旅游电影」\n\n"
        "• 免Key模式：AI 扩散实景 + 30fps 2.5D 动态天气物理（飘雪/水波/落樱/云海丁达尔光）+ 2.35:1 电影画幅\n"
        "• 真视频模式：选择 🎬 智谱 CogVideoX-Flash（官方免费）等 4 大云端引擎直出神经渲染 MP4 并在本框循环播放");
    aigcCanvasLabel_->setAlignment(Qt::AlignCenter);
    aigcCanvasLabel_->setWordWrap(true);
    aigcCanvasLabel_->setStyleSheet(
        "background:#050810; color:#cbd5e1; border:none; font-size:13px; padding:0px;");
    aigcPlayerStack_->addWidget(aigcCanvasLabel_);

#ifdef HAVE_QT_MULTIMEDIA
    aigcVideoWidget_ = new QVideoWidget();
    aigcVideoWidget_->setStyleSheet("background:#050810;");
    aigcPlayerStack_->addWidget(aigcVideoWidget_);

    aigcMediaPlayer_ = new QMediaPlayer(this);
    aigcAudioOutput_ = new QAudioOutput(this);
    aigcAudioOutput_->setVolume(0.7f);
    aigcMediaPlayer_->setAudioOutput(aigcAudioOutput_);
    aigcMediaPlayer_->setVideoOutput(aigcVideoWidget_);
    aigcMediaPlayer_->setLoops(QMediaPlayer::Infinite);
#endif

    leftCol->addWidget(aigcPlayerStack_);

    auto* playRow = new QHBoxLayout();
    playPauseBtn_ = new QPushButton("暂停播放");
    playPauseBtn_->setEnabled(false);
    playPauseBtn_->setCursor(Qt::PointingHandCursor);
    connect(playPauseBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onTogglePlayAigc);

    auto* exportBtn = new QPushButton("导出 24fps 高清视频 (MP4 / AVI)");
    exportBtn->setProperty("role", "accent");
    exportBtn->setCursor(Qt::PointingHandCursor);
    connect(exportBtn, &QPushButton::clicked, this, &DiaryMainWindow::onExportAigc);

    openVideoBtn_ = new QPushButton("外部播放器打开 MP4");
    openVideoBtn_->setProperty("role", "secondary");
    openVideoBtn_->setVisible(false);
    openVideoBtn_->setCursor(Qt::PointingHandCursor);
    connect(openVideoBtn_, &QPushButton::clicked, this, [this]() {
        if (!currentAnim_.exportedVideoPath.empty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(currentAnim_.exportedVideoPath)));
        }
    });

    playRow->addWidget(playPauseBtn_);
    playRow->addWidget(exportBtn);
    playRow->addWidget(openVideoBtn_);
    playRow->addStretch();
    leftCol->addLayout(playRow);
    contentRow->addLayout(leftCol);

    auto* rightBox = new QGroupBox("电影分镜脚本与镜头切换");
    auto* rightLayout = new QVBoxLayout(rightBox);
    storyboardList_ = new QListWidget();
    storyboardList_->setWordWrap(true);
    storyboardList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    storyboardList_->setSpacing(5);
    connect(storyboardList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < static_cast<int>(currentAnim_.frames.size()) && row != animFrameIdx_) {
            if (!currentAnim_.hasRealVideo) {
                animFrameIdx_ = row;
                animFrameProgress_ = 0.0;
                onAigcTick();
            }
        }
    });
    rightLayout->addWidget(storyboardList_);
    contentRow->addWidget(rightBox, 1);

    layout->addLayout(contentRow, 1);

    animTimer_ = new QTimer(this);
    animTimer_->setInterval(33);  // 30 FPS 丝滑子像素电影帧率
    connect(animTimer_, &QTimer::timeout, this, &DiaryMainWindow::onAigcTick);

    return page;
}

QWidget* DiaryMainWindow::createBenchmarkTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);

    auto* topRow = new QHBoxLayout();
    auto* desc = new QLabel("一键实测成员 C 自研算法性能：HashTable vs SkipList、MinHeap Top-10 vs QuickSort、倒排索引 vs KMP vs BM vs AC自动机、Huffman vs LZ77。");
    desc->setWordWrap(true);
    topRow->addWidget(desc, 1);
    auto* runBtn = new QPushButton("立即运行全量基准测试");
    connect(runBtn, &QPushButton::clicked, this, &DiaryMainWindow::onRunBenchmarks);
    topRow->addWidget(runBtn);
    layout->addLayout(topRow);

    benchTable_ = new QTableWidget(0, 5);
    benchTable_->setHorizontalHeaderLabels({"测试类别", "自研算法", "测试规模", "实测耗时 (ms)", "关键指标 / 压缩率"});
    benchTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    benchTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    benchTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(benchTable_, 1);

    return page;
}

void DiaryMainWindow::updateCategoryPillStyles() {
    for (QPushButton* pill : categoryPills_) {
        const bool active = (pill->property("catKey").toString() == activeCategory_);
        if (active) {
            pill->setStyleSheet(QStringLiteral(
                "QPushButton#CategoryPill { background:#2563eb; color:#ffffff; border:none;"
                "border-radius:14px; padding:0px 13px; font-size:12px; font-weight:700; }"));
        } else {
            pill->setStyleSheet(QStringLiteral(
                "QPushButton#CategoryPill { background:#ffffff; color:#334155; border:1px solid #cbd5e1;"
                "border-radius:14px; padding:0px 13px; font-size:12px; font-weight:600; }"
                "QPushButton#CategoryPill:hover { background:#eff6ff; color:#1d4ed8; border:1px solid #93c5fd; }"));
        }
    }
}

void DiaryMainWindow::populateDiaryFeed(const std::vector<DiaryEntry>& entries) {
    currentDisplayed_ = entries;
    const QSignalBlocker blocker(diaryFeedList_);
    diaryFeedList_->clear();

    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const auto& e = entries[static_cast<size_t>(i)];
        auto* item = new QListWidgetItem();
        const QString customAvatar =
            (session_ != nullptr && e.authorUid > 0) ? session_->avatarPathFor(e.authorUid) : QString();
        QFrame* card = buildDiaryFeedCard(e, i == 0, customAvatar);
        const int cardH = (QString::fromStdString(e.title).size() > 16) ? 136 : 114;
        item->setSizeHint(QSize(0, cardH));
        diaryFeedList_->addItem(item);
        diaryFeedList_->setItemWidget(item, card);
    }

    statusBadge_->setText(QString("📚 %1 篇真实游记").arg(diaryService_.count()));
    if (!entries.empty()) {
        diaryFeedList_->setCurrentRow(0);
        selectedDiaryId_ = entries[0].id;
        showDiaryDetail(entries[0]);
    } else {
        selectedDiaryId_ = -1;
        setDetailHtml(
            QStringLiteral("<div style='padding:28px;color:#64748b;font-size:14px;text-align:center;'>"
                           "未找到匹配的游记攻略，试试点击「重置」或切换上方分类标签。</div>"));
    }
}

void DiaryMainWindow::showDiaryDetail(const DiaryEntry& e) {
    QString tagsHtml;
    for (const auto& t : e.tags) {
        tagsHtml += QString("<span style='background:#e0f2fe;color:#0369a1;padding:3px 9px;border-radius:10px;font-size:12px;font-weight:600;'>#%1</span>&nbsp;")
                        .arg(QString::fromStdString(t).toHtmlEscaped());
    }
    QString mediaHtml;
    if (!e.imagePaths.empty() || !e.videoPaths.empty()) {
        mediaHtml = "<div style='background:#f8fafc;border:1px solid #e2e8f0;border-radius:8px;padding:10px;margin-top:12px;'>"
                    "<b style='color:#0f172a;'>多媒体附件</b><br/>";
        for (const auto& img : e.imagePaths) {
            mediaHtml += QString("<span style='color:#334155;'>📷 %1</span><br/>")
                             .arg(QString::fromStdString(img).toHtmlEscaped());
        }
        for (const auto& vid : e.videoPaths) {
            mediaHtml += QString("<span style='color:#334155;'>🎬 %1</span><br/>")
                             .arg(QString::fromStdString(vid).toHtmlEscaped());
        }
        mediaHtml += "</div>";
    }

    const QString commentsHtml = buildCommentsHtml(e);

    const QString authorQt = QString::fromStdString(e.authorName);
    const QString customAvatar =
        (session_ != nullptr && e.authorUid > 0) ? session_->avatarPathFor(e.authorUid) : QString();
    const QString authorAvatarImg = QStringLiteral(
                                        "<img src='%1' width='22' height='22' style='vertical-align:middle;'/>&nbsp;")
                                        .arg(makeAvatarDataUri(authorQt, customAvatar, 22));
    const QString ipBadge = formatIpBadge(e.ipLocation);

    const QString sourceBadge = e.sourceInfo.empty()
                                    ? QStringLiteral("本站游客原创分享")
                                    : QString::fromStdString(e.sourceInfo);
    const int pct = std::min(100, std::max(4, static_cast<int>(e.compressionRatio() * 100.0)));
    QString html = QString(
        "<table width='100%' cellspacing='0' cellpadding='14' bgcolor='#1e3a8a'>"
        "<tr><td>"
        "<span style='font-size:12px;color:#bfdbfe;'>%17<b style='color:#ffffff;'>%3</b> &nbsp;·&nbsp; 📍 %2 &nbsp;·&nbsp; %18 &nbsp;·&nbsp; 📰 %15</span><br/>"
        "<span style='font-size:17px;font-weight:bold;color:#ffffff;'>%1</span><br/>"
        "<span style='font-size:12px;color:#e0f2fe;'>🔥 热度 <b>%4</b> &nbsp;&nbsp;|&nbsp;&nbsp; ⭐ 评分 <b>%5</b>（%6 人评）</span>"
        "</td></tr></table>"
        "<p style='margin-top:10px;margin-bottom:10px;'>%7</p>"
        "<table width='100%' cellspacing='0' cellpadding='14' bgcolor='#f8fafc'>"
        "<tr><td style='line-height:1.85;font-size:13.5px;color:#1e293b;'>%8</td></tr></table>"
        "%9"
        "%16"
        "<p style='margin-top:12px;font-size:12px;color:#475569;'>"
        "<b>📦 自研无损压缩存档：%10</b>（%11 B → %12 B，压缩比 %13%）</p>"
        "<table width='100%' cellspacing='0' cellpadding='0' bgcolor='#e2e8f0'>"
        "<tr><td width='%14%' bgcolor='#2563eb' height='7'></td><td height='7'></td></tr>"
        "</table>"
    )
        .arg(QString::fromStdString(e.title).toHtmlEscaped())
        .arg(QString::fromStdString(e.destination).toHtmlEscaped())
        .arg(authorQt.toHtmlEscaped())
        .arg(e.views)
        .arg(QString::number(e.averageRating(), 'f', 2))
        .arg(e.ratingCount)
        .arg(tagsHtml)
        .arg(formatArticleBodyHtml(e.content))
        .arg(mediaHtml)
        .arg(QString::fromStdString(compressionAlgoName(e.compressionAlgo)))
        .arg(e.originalContentBytes)
        .arg(e.compressedContentBytes)
        .arg(QString::number(e.compressionRatio() * 100.0, 'f', 1))
        .arg(pct)
        .arg(sourceBadge.toHtmlEscaped())
        .arg(commentsHtml)
        .arg(authorAvatarImg)
        .arg(ipBadge.toHtmlEscaped());

    setDetailHtml(html);
}

void DiaryMainWindow::setDetailHtml(const QString& html) {
    // 富文本内联样式不受 QSS 换算器覆盖，渲染前显式过一遍
    currentDetailHtml_ = html;
    detailBrowser_->setHtml(ThemeManager::rewriteColors(html, ThemeManager::instance().isDark()));
}

void DiaryMainWindow::applyTheme() {
    if (currentDetailHtml_.isEmpty()) return;
    setDetailHtml(currentDetailHtml_);
}

void DiaryMainWindow::onRefreshRecommend() {
    auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    auto interests = splitTags(interestInput_->text());
    const size_t k = static_cast<size_t>(topKSpin_ ? topKSpin_->value() : 30);
    auto list = diaryService_.recommendTopK(std::max(k, diaryService_.count()), mode, interests);

    std::vector<DiaryEntry> filtered;
    for (const auto& e : list) {
        if (matchesDiaryCategory(e, activeCategory_)) {
            filtered.push_back(e);
            if (filtered.size() >= k) break;
        }
    }
    populateDiaryFeed(filtered);
    searchStatsLabel_->setText(QString("分类「%1」· 展示 %2 / %3 篇精选游记")
                                   .arg(activeCategory_)
                                   .arg(filtered.size())
                                   .arg(diaryService_.count()));
}

void DiaryMainWindow::onCategoryPillClicked(const QString& categoryKey) {
    activeCategory_ = categoryKey;
    updateCategoryPillStyles();
    if (unifiedSearchInput_ && !unifiedSearchInput_->text().trimmed().isEmpty()) {
        onUnifiedSearch();
    } else {
        onRefreshRecommend();
    }
}

void DiaryMainWindow::onUnifiedSearch() {
    const QString q = unifiedSearchInput_->text().trimmed();
    if (q.isEmpty()) {
        onRefreshRecommend();
        return;
    }
    const std::string query = q.toStdString();
    const auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());

    // 同时利用自研目的地倒排桶 + 全文倒排索引，去重合并结果，命中率高且保持 O(1)/O(k) 极速响应
    double elapsedMs = 0.0;
    auto byDest = diaryService_.searchByDestination(query, mode);
    auto byText = diaryService_.fullTextSearch(query, FullTextAlgo::InvertedIndex, mode, &elapsedMs);
    if (byDest.empty() && byText.empty()) {
        byText = diaryService_.fullTextSearch(query, FullTextAlgo::KMP, mode, &elapsedMs);
    }

    std::vector<DiaryEntry> merged;
    std::unordered_set<int> seen;
    for (const auto& e : byDest) {
        if (matchesDiaryCategory(e, activeCategory_) && seen.insert(e.id).second) {
            merged.push_back(e);
        }
    }
    for (const auto& e : byText) {
        if (matchesDiaryCategory(e, activeCategory_) && seen.insert(e.id).second) {
            merged.push_back(e);
        }
    }
    populateDiaryFeed(merged);
    searchStatsLabel_->setText(QString("检索「%1」命中 %2 篇 · 耗时 %3 ms")
                                   .arg(q)
                                   .arg(merged.size())
                                   .arg(QString::number(elapsedMs, 'f', 3)));
}

void DiaryMainWindow::onSearchDestination() {
    std::string dest = destSearchInput_->text().trimmed().toStdString();
    if (dest.empty()) {
        onRefreshRecommend();
        return;
    }
    auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    auto list = diaryService_.searchByDestination(dest, mode);
    populateDiaryFeed(list);
    searchStatsLabel_->setText(QString("目的地【%1】倒排桶命中 %2 篇")
                                   .arg(QString::fromStdString(dest))
                                   .arg(list.size()));
}

void DiaryMainWindow::onExactTitleSearch() {
    std::string title = exactTitleInput_->text().trimmed().toStdString();
    if (title.empty()) return;
    auto algo = (exactAlgoCombo_->currentIndex() == 0) ? ExactIndexAlgo::HashTable : ExactIndexAlgo::SkipList;
    const DiaryEntry* found = diaryService_.findByExactTitle(title, algo);
    if (found == nullptr) {
        populateDiaryFeed({});
        searchStatsLabel_->setText("未精确匹配到该标题（请检查完整游记名称）");
        return;
    }
    populateDiaryFeed({*found});
    selectedDiaryId_ = found->id;
    showDiaryDetail(*found);
    searchStatsLabel_->setText(QString("精确标题命中 · 算法：%1").arg(exactAlgoCombo_->currentText()));
}

void DiaryMainWindow::onFullTextSearch() {
    std::string query = fullTextInput_->text().trimmed().toStdString();
    if (query.empty()) {
        onRefreshRecommend();
        return;
    }
    auto algo = static_cast<FullTextAlgo>(fullTextAlgoCombo_->currentIndex());
    auto sortMode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    double elapsedMs = 0.0;
    auto list = diaryService_.fullTextSearch(query, algo, sortMode, &elapsedMs);
    populateDiaryFeed(list);
    searchStatsLabel_->setText(QString("算法：%1 · 命中 %2 篇 · %3 ms")
                                   .arg(fullTextAlgoCombo_->currentText())
                                   .arg(list.size())
                                   .arg(QString::number(elapsedMs, 'f', 4)));
}

void DiaryMainWindow::onDiaryRowChanged(int row) {
    if (row < 0 || row >= static_cast<int>(currentDisplayed_.size())) return;

    // 刷新所有卡片的选中高亮态
    for (int i = 0; i < diaryFeedList_->count(); ++i) {
        if (QWidget* w = diaryFeedList_->itemWidget(diaryFeedList_->item(i))) {
            w->setProperty("selected", i == row);
            w->style()->unpolish(w);
            w->style()->polish(w);
        }
    }

    int id = currentDisplayed_[static_cast<size_t>(row)].id;
    diaryService_.recordView(id);
    if (const DiaryEntry* updated = diaryService_.getById(id)) {
        selectedDiaryId_ = id;
        currentDisplayed_[static_cast<size_t>(row)] = *updated;
        if (QWidget* card = diaryFeedList_->itemWidget(diaryFeedList_->item(row))) {
            if (auto* vLbl = card->findChild<QLabel*>(QStringLiteral("CardViewsLbl"))) {
                vLbl->setText(QStringLiteral("🔥 %1").arg(updated->views));
            }
        }
        showDiaryDetail(*updated);
        saveRepository();
        // 浏览计数同步到服务器（只发计数增量，不重传整篇正文）
        if (remoteReady_) {
            int views = 0;
            QString viewError;
            if (auto* store = activeRemote(); store != nullptr && !store->bumpViews(id, &views, &viewError)) {
                remoteStatus_ = QStringLiteral("浏览计数同步失败：%1").arg(viewError);
            }
        }
    }
}

void DiaryMainWindow::onSubmitRating() {
    if (selectedDiaryId_ < 0) {
        motion::showToast(this, QStringLiteral("请先在左侧选择一篇旅游游记"), motion::ToastTone::Info);
        return;
    }
    const double score = rateSpin_->value();
    const QString commentText = commentInput_ ? commentInput_->text().trimmed() : QString();
    // 处于回复模式时，这条内容是回复而不是新点评：不参与评分
    const int replyTo = replyTargetId_;
    const bool isReply = replyTo != 0;

    if (commentText.isEmpty() && isReply) {
        motion::showToast(this, QStringLiteral("回复内容不能为空"), motion::ToastTone::Info);
        return;
    }

    // 服务器模式下评分/点评要带 token，先确保已登录
    QString commentAuthor = userCombo_->currentText().section(' ', 0, 0);
    if (remoteReady_ && !ensureServerSession(&commentAuthor)) {
        QMessageBox::information(this, "需要登录", "提交评分或点评需要先登录服务器账号。");
        return;
    }

    bool ok = false;
    bool synced = !remoteReady_;
    bool filteredByServer = false;
    QString syncError;

    if (!commentText.isEmpty()) {
        DiaryComment c;
        c.author = commentAuthor.toStdString();
        c.authorUid = (session_ != nullptr && session_->isLoggedIn()) ? session_->currentUid() : 0;
        c.rating = isReply ? 0.0 : score;
        c.parentId = replyTo;
        c.content = commentText.toStdString();
        c.source = isReply ? "本站用户回复" : "本站用户真实点评";
        c.date = QDate::currentDate().toString("yyyy-MM-dd").toStdString();

        // 服务器模式先经服务端违禁词与禁言/封禁校验：被拦截时绝不写入本地，并保留用户输入便于修改
        if (remoteReady_) {
            auto* store = activeRemote();
            QString serverContent;
            QString serverIpLocation;
            int serverCommentId = 0;
            synced = store != nullptr &&
                     store->addComment(selectedDiaryId_, c, &syncError, &serverContent,
                                       &serverCommentId, &filteredByServer, &serverIpLocation);
            if (!synced) {
                QMessageBox::warning(
                    this, QStringLiteral("评论未能发布"),
                    syncError.isEmpty() ? QStringLiteral("服务器拒绝了该条评论") : syncError);
                return;
            }
            if (!serverContent.isEmpty()) {
                c.content = serverContent.toStdString();
            }
            if (serverCommentId > 0) {
                c.id = serverCommentId;
            }
            if (!serverIpLocation.isEmpty()) {
                c.ipLocation = serverIpLocation.toStdString();
            }
        }

        ok = diaryService_.addComment(selectedDiaryId_, std::move(c));
        commentInput_->clear();
        if (ok) setReplyTarget(0, QString());  // 回复发出去就退出回复模式
    } else {
        if (remoteReady_) {
            auto* store = activeRemote();
            synced = store != nullptr && store->rateDiary(selectedDiaryId_, score, &syncError);
            if (!synced) {
                QMessageBox::warning(
                    this, QStringLiteral("评分未能提交"),
                    syncError.isEmpty() ? QStringLiteral("服务器拒绝了此次评分") : syncError);
                return;
            }
        }
        ok = diaryService_.rateDiary(selectedDiaryId_, score);
    }

    if (ok) {
        if (const DiaryEntry* updated = diaryService_.getById(selectedDiaryId_)) {
            const int keepId = selectedDiaryId_;
            saveRepository();
            onRefreshRecommend();
            for (int i = 0; i < static_cast<int>(currentDisplayed_.size()); ++i) {
                if (currentDisplayed_[static_cast<size_t>(i)].id == keepId) {
                    diaryFeedList_->setCurrentRow(i);
                    break;
                }
            }
            if (const DiaryEntry* latest = diaryService_.getById(keepId)) {
                showDiaryDetail(*latest);
                if (!commentText.isEmpty() && detailBrowser_ != nullptr) {
                    if (QScrollBar* sb = detailBrowser_->verticalScrollBar()) {
                        sb->setValue(sb->maximum());
                    }
                }
            }
            if (isReply) {
                if (filteredByServer) {
                    motion::showToast(
                        this,
                        QStringLiteral("回复已发送 · 触发规则的敏感词已自动打码"),
                        motion::ToastTone::Warning, 3000);
                } else {
                    motion::showToast(this, QStringLiteral("回复已发送，已实时同步至云端"),
                                      motion::ToastTone::Success, 2200);
                }
            } else {
                const QString msg =
                    filteredByServer
                        ? QStringLiteral("评价已发布（%1 分 · 均分 %2），部分敏感词已自动打码")
                              .arg(score, 0, 'f', 1)
                              .arg(updated->averageRating(), 0, 'f', 2)
                        : QStringLiteral("评价已发布 · %1 分（当前均分 %2）")
                              .arg(score, 0, 'f', 1)
                              .arg(updated->averageRating(), 0, 'f', 2);
                motion::showToast(this, msg,
                                  filteredByServer ? motion::ToastTone::Warning
                                                   : motion::ToastTone::Success,
                                  filteredByServer ? 3000 : 2400);
            }
        }
    }
}

void DiaryMainWindow::onAddImage() {
    QString path = QFileDialog::getOpenFileName(this, "选择旅游照片", "", "Images (*.png *.jpg *.jpeg *.bmp)");
    if (!path.isEmpty()) {
        pendingImages_.push_back(path.toStdString());
        mediaList_->addItem("📷 " + path);
    }
}

void DiaryMainWindow::onAddVideo() {
    QString path = QFileDialog::getOpenFileName(this, "选择旅游视频", "", "Videos (*.mp4 *.avi *.mov *.mkv)");
    if (!path.isEmpty()) {
        pendingVideos_.push_back(path.toStdString());
        mediaList_->addItem("🎬 " + path);
    }
}

void DiaryMainWindow::onPreviewCompression() {
    std::string content = writeContentEdit_->toPlainText().toStdString();
    if (content.empty()) {
        QMessageBox::warning(this, "提示", "请先输入日记正文再测试压缩效果。");
        return;
    }
    auto h = core::benchmarkCompression(content, CompressionAlgo::Huffman);
    auto l = core::benchmarkCompression(content, CompressionAlgo::LZ77);
    QString report = QString(
        "原文大小：%1 字节\n"
        "• Huffman 编码：压缩后 %2 字节（压缩比 %3%），编码 %4 ms / 解码 %5 ms，无损校验：%6\n"
        "• LZ77 滑动窗口：压缩后 %7 字节（压缩比 %8%），编码 %9 ms / 解码 %10 ms，无损校验：%11"
    )
        .arg(h.originalBytes)
        .arg(h.compressedBytes).arg(h.ratio() * 100.0, 0, 'f', 1).arg(h.encodeMs, 0, 'f', 3).arg(h.decodeMs, 0, 'f', 3)
        .arg(h.losslessVerified ? "通过" : "失败")
        .arg(l.compressedBytes).arg(l.ratio() * 100.0, 0, 'f', 1).arg(l.encodeMs, 0, 'f', 3).arg(l.decodeMs, 0, 'f', 3)
        .arg(l.losslessVerified ? "通过" : "失败");
    compressionPreviewLabel_->setText(report);
}

void DiaryMainWindow::onPublishDiary() {
    std::string title = writeTitleInput_->text().trimmed().toStdString();
    std::string dest = writeDestInput_->text().trimmed().toStdString();
    std::string content = writeContentEdit_->toPlainText().trimmed().toStdString();
    if (title.empty() || dest.empty() || content.empty()) {
        QMessageBox::warning(this, "字段不完整", "请填写日记标题、目的地和正文内容。");
        return;
    }

    // 服务器模式下发布日记需要登录：先确保有会话，再取作者名
    QString authorName = userCombo_->currentText().section(' ', 0, 0);
    if (remoteReady_) {
        QString sessionName;
        if (!ensureServerSession(&sessionName)) {
            QMessageBox::information(this, "需要登录", "发布日记需要先登录服务器账号。");
            return;
        }
        authorName = sessionName;
    }

    DiaryEntry e;
    e.title = title;
    e.destination = dest;
    e.authorName = authorName.toStdString();
    e.authorId = authorName.toStdString();
    e.tags = splitTags(writeTagsInput_->text());
    e.content = content;
    e.imagePaths = pendingImages_;
    e.videoPaths = pendingVideos_;
    e.views = 1;
    e.compressionAlgo = (compressAlgoCombo_->currentIndex() == 0) ? CompressionAlgo::Huffman : CompressionAlgo::LZ77;

    // 服务器模式下先校验禁言与违禁词，被拦截则保留内容不落本地
    int newId = 0;
    QString syncError;
    bool syncedToServer = false;
    bool filteredByServer = false;
    if (remoteReady_) {
        auto* store = activeRemote();
        e.originalContentBytes = e.content.size();
        e.compressedContentBytes = core::compressData(e.content, e.compressionAlgo).size();
        e.createdAt = static_cast<int64_t>(QDateTime::currentSecsSinceEpoch());
        syncedToServer = store != nullptr &&
                         store->pushDiary(e, &newId, &syncError, &filteredByServer);
        if (!syncedToServer) {
            QMessageBox::warning(
                this, QStringLiteral("游记未能发布"),
                syncError.isEmpty() ? QStringLiteral("服务器拒绝了此次发布") : syncError);
            return;
        }
        loadDiariesFromServer();
    } else {
        newId = diaryService_.addDiary(std::move(e));
    }
    saveRepository();

    writeTitleInput_->clear();
    writeDestInput_->clear();
    writeTagsInput_->clear();
    writeContentEdit_->clear();
    mediaList_->clear();
    pendingImages_.clear();
    pendingVideos_.clear();

    refreshAigcDiarySelector();
    onRefreshRecommend();
    const QString toastMsg =
        filteredByServer
            ? QStringLiteral("游记 #%1 已发布并同步云端（部分敏感词已自动打码）").arg(newId)
            : QStringLiteral("游记 #%1 已通过 %2 压缩并同步至云端")
                  .arg(newId)
                  .arg(compressAlgoCombo_->currentText());
    motion::showToast(this, toastMsg,
                      filteredByServer ? motion::ToastTone::Warning : motion::ToastTone::Success,
                      3000);
}

void DiaryMainWindow::refreshAigcDiarySelector() {
    aigcDiaryCombo_->clear();
    auto all = diaryService_.getAllDiaries();
    for (const auto& e : all) {
        aigcDiaryCombo_->addItem(QString("#%1 [%2] %3")
                                     .arg(e.id)
                                     .arg(QString::fromStdString(e.destination))
                                     .arg(QString::fromStdString(e.title)),
                                 e.id);
    }
}

void DiaryMainWindow::syncAigcConfigFromSaved() {
    if (!aigcProviderCombo_ || !aigcModelCombo_ || !aigcApiKeyInput_ || !aigcBaseUrlInput_) return;
    const auto saved = aigc::AigcAnimator::loadDefaultConfig();
    if (saved.apiKey.empty()) {
        return;
    }
    const QSignalBlocker b1(aigcProviderCombo_);
    const QSignalBlocker b2(aigcApiKeyInput_);
    const QSignalBlocker b3(aigcBaseUrlInput_);

    AigcProvider targetProv = saved.provider;
    QString reason;
    aigc::LlmClient::detectAigcProvider(QString::fromStdString(saved.apiKey),
                                        QString::fromStdString(saved.apiBaseUrl),
                                        &targetProv, &reason);

    const int idx = aigcProviderCombo_->findData(static_cast<int>(targetProv));
    if (idx >= 0) aigcProviderCombo_->setCurrentIndex(idx);

    aigcModelCombo_->clear();
    const QStringList presets = aigc::LlmClient::presetAigcModels(targetProv);
    aigcModelCombo_->addItems(presets);
    // 仅当保存的模型名属于当前视觉引擎的预设系列时才恢复，防止把对话/Gemini 模型名误塞给智谱视频接口！
    if (!saved.modelName.empty()) {
        const QString m = QString::fromStdString(saved.modelName).trimmed();
        if (presets.contains(m)) {
            aigcModelCombo_->setCurrentText(m);
        }
    }
    aigcApiKeyInput_->setText(QString::fromStdString(saved.apiKey));
    const QString savedUrl = QString::fromStdString(saved.apiBaseUrl).trimmed();
    // 仅当用户配置了自定义代理/中转站地址时才填入接口地址框；官方默认地址留空，切换厂商时绝不串台！
    if (!savedUrl.isEmpty() && !aigc::LlmClient::isOfficialDefaultBaseUrl(savedUrl)) {
        aigcBaseUrlInput_->setText(savedUrl);
    } else {
        aigcBaseUrlInput_->clear();
    }
    aigcBaseUrlInput_->setPlaceholderText(
        QString("留空默认 %1（仅中转/代理时填写）").arg(aigc::LlmClient::defaultAigcBaseUrl(targetProv)));
    if (aigcDetectBadge_) {
        aigcDetectBadge_->setText(
            QString("✦ 已同步：%1").arg(aigc::LlmClient::aigcProviderDisplayName(targetProv)));
        aigcDetectBadge_->setStyleSheet(
            "background:#ecfdf5; color:#047857; border:1px solid #6ee7b7; padding:4px 11px;"
            "border-radius:11px; font-size:11.5px; font-weight:700;");
    }
}

void DiaryMainWindow::runAigcDemo() {
    if (mainTabs_) mainTabs_->setCurrentIndex(2);
    if (aigcApiKeyInput_ && aigcApiKeyInput_->text().trimmed().isEmpty()) {
        const int idx = aigcProviderCombo_->findData(static_cast<int>(AigcProvider::PollinationsFreeAI));
        if (idx >= 0) aigcProviderCombo_->setCurrentIndex(idx);
    }
    // 优先展示故宫雪景（2.5D 飘雪电影效果惊艳）
    for (int i = 0; i < aigcDiaryCombo_->count(); ++i) {
        if (aigcDiaryCombo_->itemData(i).toInt() == 2) {
            aigcDiaryCombo_->setCurrentIndex(i);
            break;
        }
    }
    onGenerateAigc();
}

void DiaryMainWindow::onGenerateAigc() {
    if (aigcDiaryCombo_->count() == 0) return;
    int diaryId = aigcDiaryCombo_->currentData().toInt();
    const DiaryEntry* diary = diaryService_.getById(diaryId);
    if (!diary) return;

    aigc::LlmEndpointConfig cfg;
    cfg.provider = static_cast<AigcProvider>(aigcProviderCombo_->currentData().toInt());
    if (aigcBaseUrlInput_ && !aigcBaseUrlInput_->text().trimmed().isEmpty()) {
        cfg.apiBaseUrl = aigcBaseUrlInput_->text().trimmed().toStdString();
    }
    if (aigcModelCombo_ && !aigcModelCombo_->currentText().trimmed().isEmpty()) {
        cfg.modelName = aigcModelCombo_->currentText().trimmed().toStdString();
    }
    if (!aigcApiKeyInput_->text().trimmed().isEmpty()) {
        cfg.apiKey = aigc::LlmClient::sanitizeApiKey(aigcApiKeyInput_->text()).toStdString();
    }

    if (cfg.provider != AigcProvider::PollinationsFreeAI && cfg.apiKey.empty()) {
        aigcProviderLabel_->setText("提示：当前所选大模型未填 API Key，已自动回退到免 Key 30fps 2.5D 实景电影模式...");
        aigcProviderLabel_->setStyleSheet("color:#b45309; font-weight:600;");
        cfg.provider = AigcProvider::PollinationsFreeAI;
    } else {
        aigcProviderLabel_->setStyleSheet("color:#334155; font-weight:600;");
    }

    animTimer_->stop();
#ifdef HAVE_QT_MULTIMEDIA
    if (aigcMediaPlayer_) aigcMediaPlayer_->stop();
#endif

    generateBtn_->setEnabled(false);
    aigcProgressBar_->setVisible(true);
    aigcProgressBar_->setRange(0, 4);
    aigcProgressBar_->setValue(0);

    currentAnimDest_ = diary->destination;
    currentAnimStyle_ = aigcStyleCombo_->currentText().toStdString();
    currentAnim_ = aigc::AigcAnimator::generateAiAnimation(
        *diary, currentAnimStyle_, cfg,
        [this](int cur, int total, const QString& status) {
            aigcProgressBar_->setRange(0, total);
            aigcProgressBar_->setValue(cur);
            aigcProviderLabel_->setText(status);
        });

    generateBtn_->setEnabled(true);
    aigcProgressBar_->setVisible(false);

    if (!currentAnim_.errorMessage.empty() && !currentAnim_.usedRemoteAi) {
        aigcProviderLabel_->setStyleSheet("color:#dc2626; font-weight:700; font-size:12px;");
        aigcProviderLabel_->setText(QString("⚠ 调用诊断：%1").arg(QString::fromStdString(currentAnim_.providerSummary)));
        aigcProviderLabel_->setToolTip(QString::fromStdString(currentAnim_.errorMessage));
    } else if (!currentAnim_.errorMessage.empty() && currentAnim_.usedRemoteAi) {
        aigcProviderLabel_->setStyleSheet("color:#b45309; font-weight:700; font-size:12px;");
        aigcProviderLabel_->setText(QString("✦ %1").arg(QString::fromStdString(currentAnim_.providerSummary)));
        aigcProviderLabel_->setToolTip(QStringLiteral("原接口返回信息：\n") + QString::fromStdString(currentAnim_.errorMessage));
    } else {
        aigcProviderLabel_->setStyleSheet("color:#0f172a; font-weight:600; font-size:12px;");
        aigcProviderLabel_->setText(QString("✦ 引擎：%1 | 主题：%2")
                                        .arg(QString::fromStdString(currentAnim_.providerSummary))
                                        .arg(QString::fromStdString(currentAnim_.overallTheme)));
        aigcProviderLabel_->setToolTip(QString());
    }

    openVideoBtn_->setVisible(currentAnim_.hasRealVideo && !currentAnim_.exportedVideoPath.empty());

    storyboardList_->clear();
    for (const auto& f : currentAnim_.frames) {
        const QString tag = currentAnim_.hasRealVideo
                                ? QStringLiteral("🎬 云端真视频")
                                : (f.generatedByAi ? QStringLiteral("✦ AI实景+物理动效") : QStringLiteral("📷 本地/渲染"));
        storyboardList_->addItem(QString("[%1] %2\n%3")
                                     .arg(tag)
                                     .arg(QString::fromStdString(f.sceneTitle))
                                     .arg(QString::fromStdString(f.narration)));
    }

    // 若成功生成云端真实 MP4 视频，直接切至内置 Qt6 硬件解码影院循环播放！
#ifdef HAVE_QT_MULTIMEDIA
    if (currentAnim_.hasRealVideo && !currentAnim_.exportedVideoPath.empty() &&
        aigcMediaPlayer_ && aigcPlayerStack_) {
        const QString absPath = QFileInfo(QString::fromStdString(currentAnim_.exportedVideoPath)).absoluteFilePath();
        aigcPlayerStack_->setCurrentIndex(1);
        aigcMediaPlayer_->setSource(QUrl::fromLocalFile(absPath));
        aigcMediaPlayer_->setLoops(QMediaPlayer::Infinite);
        aigcMediaPlayer_->play();
        animPlaying_ = true;
        playPauseBtn_->setEnabled(true);
        playPauseBtn_->setText("暂停真视频");
        return;
    }
#endif

    // 否则切换回 30fps 2.5D 实景动态天气物理电影模式
    if (aigcPlayerStack_) aigcPlayerStack_->setCurrentIndex(0);
    if (!currentAnim_.frames.empty()) {
        animFrameIdx_ = 0;
        animFrameProgress_ = 0.28;  // 初始画面稳定饱满且动效粒子舒展
        animPlaying_ = true;
        playPauseBtn_->setEnabled(true);
        playPauseBtn_->setText("暂停播放");
        animTimer_->start();
        onAigcTick();
    }
}

void DiaryMainWindow::onTogglePlayAigc() {
    if (currentAnim_.frames.empty()) return;
    animPlaying_ = !animPlaying_;

#ifdef HAVE_QT_MULTIMEDIA
    if (currentAnim_.hasRealVideo && aigcMediaPlayer_ && aigcPlayerStack_ && aigcPlayerStack_->currentIndex() == 1) {
        if (animPlaying_) {
            playPauseBtn_->setText("暂停真视频");
            aigcMediaPlayer_->play();
        } else {
            playPauseBtn_->setText("继续播放真视频");
            aigcMediaPlayer_->pause();
        }
        return;
    }
#endif

    if (animPlaying_) {
        playPauseBtn_->setText("暂停播放");
        animTimer_->start();
    } else {
        playPauseBtn_->setText("继续播放");
        animTimer_->stop();
    }
}

void DiaryMainWindow::onAigcTick() {
    if (currentAnim_.frames.empty()) return;
    const int n = static_cast<int>(currentAnim_.frames.size());
    const auto& frame = currentAnim_.frames[static_cast<size_t>(animFrameIdx_)];
    const auto* nextFrame = (n > 1) ? &currentAnim_.frames[static_cast<size_t>((animFrameIdx_ + 1) % n)] : nullptr;

    const int w = std::max(640, aigcCanvasLabel_->width());
    const int h = std::max(360, aigcCanvasLabel_->height());
    QImage img = aigc::AigcAnimator::renderAnimatedFrame(
        frame, nextFrame, currentAnimDest_, currentAnimStyle_, animFrameProgress_, n, w, h);
    aigcCanvasLabel_->setPixmap(QPixmap::fromImage(img));
    if (storyboardList_->currentRow() != animFrameIdx_) {
        const QSignalBlocker blocker(storyboardList_);
        storyboardList_->setCurrentRow(animFrameIdx_);
    }

    animFrameProgress_ += 0.0085;  // 30fps × ~118 帧 ≈ 3.9 秒/幕，如实景航拍纪录片般舒展流畅
    if (animFrameProgress_ >= 1.0) {
        animFrameProgress_ = 0.0;
        animFrameIdx_ = (animFrameIdx_ + 1) % n;
    }
}

void DiaryMainWindow::onExportAigc() {
    if (currentAnim_.frames.empty()) {
        QMessageBox::information(this, "提示", "请先生成旅游动画分镜。");
        return;
    }
    std::string outPath = aigc::AigcAnimator::exportAnimation(
        currentAnim_, currentAnimDest_, currentAnimStyle_, "aigc_output/latest_animation");
    if (outPath.empty()) {
        QMessageBox::warning(this, "导出失败", "无法创建输出目录。");
        return;
    }
    QMessageBox::information(this, "导出完成",
                             QString("旅游动画已导出至：\n%1").arg(QString::fromStdString(outPath)));
}

void DiaryMainWindow::onRunBenchmarks() {
    auto rows = services::DiaryService::runPerformanceBenchmarks();
    benchTable_->setRowCount(static_cast<int>(rows.size()));
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const auto& r = rows[static_cast<size_t>(i)];
        benchTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(r.category)));
        benchTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(r.algorithm)));
        benchTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(r.datasetDesc)));
        benchTable_->setItem(i, 3, new QTableWidgetItem(QString::number(r.timeMs, 'f', 4)));
        benchTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(r.extraMetric)));
    }
    benchTable_->resizeColumnToContents(0);
    benchTable_->resizeColumnToContents(3);
}

}  // namespace travel::ui
