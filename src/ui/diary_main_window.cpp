#include "ui/diary_main_window.h"
#include "ui/comment_action.h"

#include "theme.h"

#include <QBuffer>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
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
#include <QSlider>
#include <QSplitter>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#ifdef HAVE_QT_MULTIMEDIA
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QVideoWidget>
#endif
#include <algorithm>
#include <sstream>
#include <unordered_set>

#include "aigc_studio_widget.h"
#include "aigc/llm_client.h"
#include "app_theme.h"
#include "core/compression.h"
#include "diary_art_widgets.h"
#include "emoji_picker.h"
#include <QScrollBar>  // 点赞与刷新后保持阅读滚动位置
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

}  // namespace

QString DiaryMainWindow::currentVoterName() const {
    // 离线模式以当前会话身份投票（users.csv 用户名唯一）；
    // 服务器模式投票本身要令牌，这里返回的名字只用于界面判断「我赞过没有」。
    return selectedUserName_;
}

QWidget* DiaryMainWindow::buildCommentsSection(const DiaryEntry& entry) {
    commentButtons_.clear();

    auto* section = new QWidget();
    section->setStyleSheet(QStringLiteral("background:transparent;"));
    auto* root = new QVBoxLayout(section);
    root->setContentsMargins(0, 6, 0, 4);
    root->setSpacing(10);

    const auto threads = buildCommentThreads(entry.comments);
    const int topCount = static_cast<int>(threads.size());
    const int replyCount = static_cast<int>(entry.comments.size()) - topCount;
    const DiaryMoodPalette mood = diaryMoodFor(entry);

    // 评论区艺术标题栏
    auto* headerRow = new QHBoxLayout();
    headerRow->setSpacing(8);

    auto* hdrIcon = new QLabel(section);
    hdrIcon->setPixmap(makeVectorCommentPixmap(16, mood.accent));
    hdrIcon->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    headerRow->addWidget(hdrIcon);

    auto* hdrTitle = new QLabel(QStringLiteral("真实游客评价与避坑手记"), section);
    ThemeManager::instance().setSheet(
        hdrTitle, QStringLiteral("QLabel { font-size:15px; font-weight:800; color:#0f172a; }"));
    headerRow->addWidget(hdrTitle);

    auto* cntPill = new QLabel(QStringLiteral("%1 条主评 · %2 条回复").arg(topCount).arg(replyCount), section);
    ThemeManager::instance().setSheet(
        cntPill,
        QStringLiteral("QLabel { background:#f1f5f9; color:#475569; padding:2px 10px;"
                       "border-radius:10px; font-size:11.5px; font-weight:700; }"));
    headerRow->addWidget(cntPill);
    headerRow->addStretch(1);

    auto* hintLbl = new QLabel(QStringLiteral("轻点赞同 / 点踩 / 回复参与互动"), section);
    ThemeManager::instance().setSheet(
        hintLbl, QStringLiteral("QLabel { font-size:11.5px; color:#94a3b8; }"));
    headerRow->addWidget(hintLbl);
    root->addLayout(headerRow);

    if (entry.comments.empty()) {
        auto* emptyCard = new QFrame(section);
        ThemeManager::instance().setSheet(
            emptyCard,
            QStringLiteral("QFrame { background:#f8fafc; border:1px dashed #cbd5e1; border-radius:13px; }"));
        auto* elay = new QVBoxLayout(emptyCard);
        elay->setContentsMargins(18, 22, 18, 22);
        auto* etxt = new QLabel(QStringLiteral("暂无游客点评，成为第一位写下真实感受的旅友吧 ✦"), emptyCard);
        etxt->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            etxt, QStringLiteral("QLabel { color:#64748b; font-size:13px; background:transparent; }"));
        elay->addWidget(etxt);
        root->addWidget(emptyCard);
        return section;
    }

    const QString voter = currentVoterName();
    const std::string voterStd = voter.toStdString();

    auto buildCard = [&](const DiaryComment& c, bool isReply) -> QFrame* {
        const QString authorQt = QString::fromStdString(c.author);
        const QString customAvatar =
            (session_ != nullptr && c.authorUid > 0) ? session_->avatarPathFor(c.authorUid) : QString();
        const int avSize = isReply ? 22 : 28;
        const QString ipBadge = formatIpBadge(c.ipLocation);
        const QString contentQt = QString::fromStdString(c.content);
        const bool isHidden = (contentQt == QStringLiteral("[该评论因违规已被管理员屏蔽]"));

        auto* card = new QFrame(section);
        if (isHidden) {
            ThemeManager::instance().setSheet(
                card,
                QStringLiteral("QFrame { background:#fef2f2; border:1px dashed #fca5a5; border-radius:12px; }"));
        } else if (isReply) {
            ThemeManager::instance().setSheet(
                card,
                QStringLiteral("QFrame { background:#f8fafc; border:1px solid #e6ebf2; border-radius:12px; }"));
        } else {
            ThemeManager::instance().setSheet(
                card,
                QStringLiteral("QFrame { background:#ffffff; border:1px solid #e6ebf2; border-radius:13px; }"));
        }

        auto* lay = new QVBoxLayout(card);
        lay->setContentsMargins(isReply ? 13 : 16, isReply ? 10 : 13, isReply ? 13 : 16, isReply ? 10 : 12);
        lay->setSpacing(8);

        // 评论顶行：头像 + 作者 + 星级徽章 + 来源/日期/IP
        auto* topRow = new QHBoxLayout();
        topRow->setSpacing(8);

        auto* avLbl = new QLabel(card);
        avLbl->setFixedSize(avSize, avSize);
        avLbl->setPixmap(makeCircularAvatarPixmap(authorQt, customAvatar, avSize));
        avLbl->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
        topRow->addWidget(avLbl);

        auto* authorLbl = new QLabel(authorQt, card);
        ThemeManager::instance().setSheet(
            authorLbl,
            QStringLiteral("QLabel { font-size:%1px; font-weight:800; color:#1e293b; background:transparent; }")
                .arg(isReply ? 12.5 : 13.0));
        topRow->addWidget(authorLbl);

        if (!isReply && !isHidden && c.rating > 0.05) {
            auto* starChip = new QFrame(card);
            ThemeManager::instance().setSheet(
                starChip,
                QStringLiteral("QFrame { background:#fffbeb; border:1px solid #fde68a; border-radius:9px; }"));
            auto* slay = new QHBoxLayout(starChip);
            slay->setContentsMargins(6, 1, 7, 1);
            slay->setSpacing(3);
            auto* sic = new QLabel(starChip);
            sic->setPixmap(makeVectorStarPixmap(11, QColor(0xd9, 0x77, 0x06)));
            sic->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
            slay->addWidget(sic);
            auto* stx = new QLabel(QString::number(c.rating, 'f', 1), starChip);
            ThemeManager::instance().setSheet(
                stx,
                QStringLiteral("QLabel { color:#b45309; font-size:11px; font-weight:800; background:transparent; }"));
            slay->addWidget(stx);
            topRow->addWidget(starChip);
        }

        const QString metaTxt = QStringLiteral("%1 · %2 · %3")
                                    .arg(QString::fromStdString(c.source), QString::fromStdString(c.date), ipBadge);
        auto* metaLbl = new ElidedLabel(metaTxt, card);
        ThemeManager::instance().setSheet(
            metaLbl, QStringLiteral("QLabel { font-size:11px; color:#94a3b8; background:transparent; }"));
        topRow->addWidget(metaLbl, 1);
        lay->addLayout(topRow);

        // 评论正文
        if (isHidden) {
            auto* hiddenLbl = new QLabel(QStringLiteral("该评论因违规已被管理员屏蔽"), card);
            ThemeManager::instance().setSheet(
                hiddenLbl,
                QStringLiteral("QLabel { font-size:12.5px; color:#b91c1c; font-style:italic; background:transparent; }"));
            lay->addWidget(hiddenLbl);
            return card;
        }

        auto* bodyLbl = new QLabel(contentQt, card);
        bodyLbl->setWordWrap(true);
        bodyLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        ThemeManager::instance().setSheet(
            bodyLbl,
            QStringLiteral("QLabel { font-size:%1px; color:#334155; background:transparent; }")
                .arg(isReply ? 12.5 : 13.0));
        lay->addWidget(bodyLbl);

        // 精绘矢量互动操作栏：点赞 / 点踩 / 回复
        const int mine = commentReactionOf(c, voterStd);
        auto* actRow = new QHBoxLayout();
        actRow->setContentsMargins(0, 2, 0, 0);
        actRow->setSpacing(8);

        auto* likeBtn = new ReactionPillButton(ReactionPillButton::Kind::Like, card);
        likeBtn->setCount(c.likes);
        likeBtn->setActive(mine == 1, false);
        likeBtn->setToolTip(QStringLiteral("赞同这条真实评价"));

        auto* dislikeBtn = new ReactionPillButton(ReactionPillButton::Kind::Dislike, card);
        dislikeBtn->setCount(c.dislikes);
        dislikeBtn->setActive(mine == -1, false);
        dislikeBtn->setToolTip(QStringLiteral("踩一下（反馈不实用或有误）"));

        auto* replyBtn = new ReactionPillButton(ReactionPillButton::Kind::Reply, card);
        replyBtn->setActive(activeReplyBtnId_ == c.id, false);
        replyBtn->setToolTip(QStringLiteral("追问或回复 @%1").arg(authorQt));

        const int cid = c.id;
        connect(likeBtn, &QAbstractButton::clicked, this, [this, cid]() {
            onCommentAnchorClicked(QUrl(commentHref(CommentAction::Like, cid)));
        });
        connect(dislikeBtn, &QAbstractButton::clicked, this, [this, cid]() {
            onCommentAnchorClicked(QUrl(commentHref(CommentAction::Dislike, cid)));
        });
        connect(replyBtn, &QAbstractButton::clicked, this, [this, cid]() {
            onCommentAnchorClicked(QUrl(commentHref(CommentAction::Reply, cid)));
        });

        commentButtons_.insert(cid, CommentActionWidgets{likeBtn, dislikeBtn, replyBtn});

        actRow->addWidget(likeBtn);
        actRow->addWidget(dislikeBtn);
        actRow->addWidget(replyBtn);
        actRow->addStretch(1);
        lay->addLayout(actRow);

        return card;
    };

    for (const auto& t : threads) {
        root->addWidget(buildCard(t.root, false));
        if (t.replies.empty()) continue;

        // 楼中楼回复串：左侧柔和纵线引导
        auto* threadWrap = new QWidget(section);
        threadWrap->setStyleSheet(QStringLiteral("background:transparent;"));
        auto* twLay = new QHBoxLayout(threadWrap);
        twLay->setContentsMargins(20, 0, 0, 2);
        twLay->setSpacing(10);

        auto* rail = new QFrame(threadWrap);
        rail->setFixedWidth(2);
        ThemeManager::instance().setSheet(
            rail, QStringLiteral("QFrame { background:#cbd5e1; border-radius:1px; border:none; }"));
        twLay->addWidget(rail);

        auto* repCol = new QVBoxLayout();
        repCol->setContentsMargins(0, 0, 0, 0);
        repCol->setSpacing(7);
        for (const auto& r : t.replies) {
            repCol->addWidget(buildCard(r, true));
        }
        twLay->addLayout(repCol, 1);
        root->addWidget(threadWrap);
    }

    return section;
}

void DiaryMainWindow::updateReplyButtonHighlights() {
    for (auto it = commentButtons_.begin(); it != commentButtons_.end(); ++it) {
        if (it.value().replyBtn != nullptr) {
            it.value().replyBtn->setActive(it.key() == activeReplyBtnId_, false);
        }
    }
}

void DiaryMainWindow::refreshDetailKeepingScroll() {
    if (selectedDiaryId_ < 0) return;
    const DiaryEntry* latest = diaryService_.getById(selectedDiaryId_);
    if (latest == nullptr) return;
    if (detailScrollArea_ == nullptr || detailScrollArea_->verticalScrollBar() == nullptr) {
        showDiaryDetail(*latest, false);
        return;
    }
    const int scroll = detailScrollArea_->verticalScrollBar()->value();
    showDiaryDetail(*latest, false);
    QTimer::singleShot(0, this, [this, scroll]() {
        if (detailScrollArea_ != nullptr && detailScrollArea_->verticalScrollBar() != nullptr) {
            detailScrollArea_->verticalScrollBar()->setValue(scroll);
        }
    });
}

void DiaryMainWindow::setReplyTarget(int commentId, const QString& authorName) {
    replyTargetId_ = commentId;
    replyTargetAuthor_ = authorName;
    if (commentId == 0) {
        activeReplyBtnId_ = 0;
    }
    updateReplyButtonHighlights();
    updateReplyBar();
}

void DiaryMainWindow::updateReplyBar() {
    if (replyBar_ == nullptr || replyLabel_ == nullptr) return;
    const bool replying = replyTargetId_ != 0;
    motion::setExpanded(replyBar_, replying);
    if (starRatingBar_ != nullptr) {
        starRatingBar_->setVisible(!replying);
    }
    if (replying) {
        replyLabel_->setText(QStringLiteral("✦ 正在回复 @%1").arg(replyTargetAuthor_));
        if (commentInput_ != nullptr) {
            commentInput_->setPlaceholderText(
                QStringLiteral("回复 @%1：补充你的追问或实测反馈…").arg(replyTargetAuthor_));
            commentInput_->setFocus();
        }
    } else if (commentInput_ != nullptr) {
        commentInput_->setPlaceholderText(
            QStringLiteral("写下你的真实游览评价或避坑建议（支持表情）..."));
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
        activeReplyBtnId_ = commentId;
        if (auto it = commentButtons_.find(commentId);
            it != commentButtons_.end() && it.value().replyBtn != nullptr) {
            it.value().replyBtn->triggerBurst();
        }
        setReplyTarget(rootId, who);
        return;
    }

    const int kind = act.kind == CommentAction::Like ? 1 : -1;

    const QString voter = currentVoterName();
    if (voter.isEmpty()) {
        motion::showToast(this, QStringLiteral("请先在顶部选择或登录账号后再表态"), motion::ToastTone::Info);
        return;
    }
    int finalLikes = target->likes;
    int finalDislikes = target->dislikes;
    int finalMine = 0;
    if (remoteReady_) {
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
            QMessageBox::warning(this, "操作失败", err.isEmpty() ? "服务器未响应" : err);
            return;
        }
        finalLikes = likes;
        finalDislikes = dislikes;
        finalMine = mine;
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
        if (const DiaryEntry* latest = diaryService_.getById(selectedDiaryId_)) {
            for (const auto& c : latest->comments) {
                if (c.id != commentId) continue;
                finalLikes = c.likes;
                finalDislikes = c.dislikes;
                finalMine = commentReactionOf(c, voter.toStdString());
                break;
            }
        }
    }

    // 原地更新赞/踩胶囊按钮并播放粒子/波纹交互动效（不重排文档、零闪烁、不跳滚动条）
    if (auto it = commentButtons_.find(commentId); it != commentButtons_.end()) {
        if (it.value().likeBtn != nullptr) {
            it.value().likeBtn->setCount(finalLikes);
            it.value().likeBtn->setActive(finalMine == 1, kind == 1);
            if (kind == 1 && finalMine != 1) it.value().likeBtn->triggerBurst();
        }
        if (it.value().dislikeBtn != nullptr) {
            it.value().dislikeBtn->setCount(finalDislikes);
            it.value().dislikeBtn->setActive(finalMine == -1, kind == -1);
            if (kind == -1 && finalMine != -1) it.value().dislikeBtn->triggerBurst();
        }
    } else {
        refreshDetailKeepingScroll();
    }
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

QString formatArticleBodyHtml(const std::string& rawContent) {
    QString raw = QString::fromStdString(rawContent);
    raw.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    static const QRegularExpression kBoldRe(QStringLiteral("\\*\\*(.+?)\\*\\*"));
    const QStringList paras = raw.split(QRegularExpression(QStringLiteral("\n{2,}")), Qt::SkipEmptyParts);
    QStringList out;
    out.reserve(paras.size());
    for (int i = 0; i < paras.size(); ++i) {
        QString p = paras[i].trimmed().toHtmlEscaped();
        p.replace(kBoldRe, QStringLiteral("<b style='color:#0f172a;'>\\1</b>"));
        p.replace(QStringLiteral("\n"), QStringLiteral("<br/>"));
        const int mb = (i + 1 < paras.size()) ? 7 : 0;
        out.append(QStringLiteral("<p style='margin:0 0 %1px 0; line-height:1.68;'>%2</p>").arg(mb).arg(p));
    }
    return out.join(QString());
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
        if (me->interestTags.size() > 0) {
            QStringList tags;
            for (int i = 0; i < me->interestTags.size(); ++i) {
                tags << QString::fromStdString(me->interestTags[i]);
            }
            currentInterestTags_ = tags.join(QStringLiteral(","));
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
        currentInterestTags_ = QStringLiteral("摄影,历史,自然");
    }
}

// 写操作需要服务器会话：优先复用全局 UserSession 令牌，未登录时再弹一次登录框。
bool DiaryMainWindow::ensureServerSession(QString* outName) {
    if (!remoteReady_) {
        if (outName != nullptr) {
            *outName = !selectedUserName_.isEmpty() ? selectedUserName_ : QStringLiteral("游客");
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
    const int keepScroll = (detailScrollArea_ != nullptr && detailScrollArea_->verticalScrollBar() != nullptr)
                               ? detailScrollArea_->verticalScrollBar()->value()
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
                    if (auto* card = qobject_cast<DiaryFeedCardWidget*>(
                            diaryFeedList_->itemWidget(diaryFeedList_->item(r)))) {
                        card->setSelected(r == i);
                    }
                }
                selectedDiaryId_ = keepId;
                break;
            }
        }
        if (const DiaryEntry* latest = diaryService_.getById(keepId)) {
            showDiaryDetail(*latest, false);
            QTimer::singleShot(0, this, [this, keepScroll]() {
                if (detailScrollArea_ != nullptr && detailScrollArea_->verticalScrollBar() != nullptr) {
                    detailScrollArea_->verticalScrollBar()->setValue(keepScroll);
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
    if (aigcStudio_) {
        aigcStudio_->stopPlayback();
    }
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
    topBar->setSpacing(8);
    auto* titleLabel = new QLabel("✦ 旅记画刊 · 真实游记与 AIGC 旅游微电影");
    ThemeManager::instance().setSheet(
        titleLabel, QStringLiteral("QLabel { font-size:17px; font-weight:800; color:#0f172a; }"));
    topBar->addWidget(titleLabel);
    topBar->addStretch();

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
    mainTabs_->addTab(createAigcTab(), "③ AI 视频创作 (AIGC)");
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
    topKSpin_->setRange(1, 500);
    topKSpin_->setValue(30);
    topKSpin_->setFixedWidth(72);
    advRow1->addWidget(topKSpin_);

    auto* recBtn = new QPushButton("最小堆 Top-K 推荐");
    connect(recBtn, &QPushButton::clicked, this, &DiaryMainWindow::onTopKRecommend);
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
    rightLayout->setSpacing(10);

    // 杂志式艺术阅读画布容器（圆角书页壳 + 平滑原生滚动区）
    auto* detailShell = new QFrame();
    detailShell->setObjectName(QStringLiteral("DiaryDetailShell"));
    ThemeManager::instance().setSheet(
        detailShell,
        QStringLiteral("QFrame#DiaryDetailShell { background:#ffffff; border:1px solid #e4e9f2;"
                       "border-radius:16px; }"));
    auto* shellLay = new QVBoxLayout(detailShell);
    shellLay->setContentsMargins(2, 2, 2, 2);
    shellLay->setSpacing(0);

    detailScrollArea_ = new QScrollArea(detailShell);
    detailScrollArea_->setWidgetResizable(true);
    detailScrollArea_->setFrameShape(QFrame::NoFrame);
    detailScrollArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    detailScrollArea_->setStyleSheet(QStringLiteral(
        "QScrollArea { background:transparent; border:none; }"
        "QScrollArea > QWidget > QWidget { background:transparent; }"));
    shellLay->addWidget(detailScrollArea_, 1);
    rightLayout->addWidget(detailShell, 1);

    // 底部一体化互动点评卡片（含平滑展开的回复条、五星评分互动条、发表与 AI 微电影按钮）
    auto* composerCard = new QFrame();
    composerCard->setObjectName(QStringLiteral("DiaryComposerCard"));
    ThemeManager::instance().setSheet(
        composerCard,
        QStringLiteral("QFrame#DiaryComposerCard { background:#ffffff; border:1px solid #e4e9f2;"
                       "border-radius:14px; }"));
    auto* composerVBox = new QVBoxLayout(composerCard);
    composerVBox->setContentsMargins(12, 9, 12, 9);
    composerVBox->setSpacing(7);

    // 回复模式提示条：平常完全隐藏，点「回复」平滑展开
    replyBar_ = new QFrame(composerCard);
    ThemeManager::instance().setSheet(
        replyBar_,
        QStringLiteral("QFrame { background:#eff6ff; border:1px solid #bfdbfe; border-radius:10px; }"));
    auto* replyRow = new QHBoxLayout(replyBar_);
    replyRow->setContentsMargins(10, 4, 8, 4);
    replyRow->setSpacing(8);
    replyLabel_ = new QLabel(replyBar_);
    ThemeManager::instance().setSheet(
        replyLabel_, QStringLiteral("QLabel { color:#0369a1; font-size:12px; font-weight:700; background:transparent; }"));
    replyRow->addWidget(replyLabel_);
    replyRow->addStretch(1);
    replyCancelBtn_ = new QPushButton(QStringLiteral("取消回复"), replyBar_);
    replyCancelBtn_->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().setSheet(
        replyCancelBtn_,
        QStringLiteral("QPushButton { background:#ffffff; color:#475569; border:1px solid #cbd5e1;"
                       "border-radius:8px; padding:2px 10px; font-size:11.5px; font-weight:600; }"
                       "QPushButton:hover { background:#e2e8f0; color:#0f172a; }"));
    connect(replyCancelBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onCancelReply);
    replyRow->addWidget(replyCancelBtn_);
    replyBar_->setVisible(false);
    composerVBox->addWidget(replyBar_);

    auto* rateBar = new QHBoxLayout();
    rateBar->setSpacing(8);
    commentInput_ = new QLineEdit(composerCard);
    commentInput_->setPlaceholderText("写下你的真实游览评价或避坑建议（支持表情）...");
    commentInput_->setMinimumHeight(34);
    auto* commentEmojiBtn = createEmojiPickerButton(commentInput_, this, 34);
    rateBar->addWidget(commentEmojiBtn);
    rateBar->addWidget(commentInput_, 1);

    starRatingBar_ = new StarRatingBar(composerCard);
    starRatingBar_->setRating(5.0);
    starRatingBar_->setToolTip(QStringLiteral("滑动或点击星级（支持 0.5 分精确评分）"));
    rateBar->addWidget(starRatingBar_);

    auto* rateBtn = new QPushButton("发表评价", composerCard);
    rateBtn->setMinimumHeight(34);
    rateBtn->setCursor(Qt::PointingHandCursor);
    connect(rateBtn, &QPushButton::clicked, this, &DiaryMainWindow::onSubmitRating);
    connect(commentInput_, &QLineEdit::returnPressed, this, &DiaryMainWindow::onSubmitRating);
    rateBar->addWidget(rateBtn);

    auto* toCinemaBtn = new QPushButton("🎬 拍成 AI 电影", composerCard);
    toCinemaBtn->setProperty("role", "purple");
    toCinemaBtn->setMinimumHeight(34);
    toCinemaBtn->setCursor(Qt::PointingHandCursor);
    connect(toCinemaBtn, &QPushButton::clicked, this, [this]() {
        if (selectedDiaryId_ < 0 || !aigcStudio_ || !mainTabs_) return;
        const DiaryEntry* diary = diaryService_.getById(selectedDiaryId_);
        if (!diary) return;
        mainTabs_->setCurrentIndex(2);
        aigcStudio_->loadFromDiaryAndGenerate(*diary);
    });
    rateBar->addWidget(toCinemaBtn);
    composerVBox->addLayout(rateBar);
    rightLayout->addWidget(composerCard);

    splitter->addWidget(rightPanel);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 7);
    splitter->setSizes({320, 860});
    layout->addWidget(splitter, 1);

    return page;
}

QWidget* DiaryMainWindow::createWriteTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    auto* studioCard = new QFrame(page);
    studioCard->setObjectName(QStringLiteral("WriteStudioCard"));
    ThemeManager::instance().setSheet(
        studioCard,
        QStringLiteral("QFrame#WriteStudioCard { background:#ffffff; border:1px solid #e4e9f2;"
                       "border-radius:16px; }"));
    auto* cardVBox = new QVBoxLayout(studioCard);
    cardVBox->setContentsMargins(20, 16, 20, 18);
    cardVBox->setSpacing(12);

    auto* studioTitle = new QLabel(QStringLiteral("✦ 游记创作手账 · 图文视频记录与无损压缩归档"), studioCard);
    ThemeManager::instance().setSheet(
        studioTitle, QStringLiteral("QLabel { font-size:15px; font-weight:800; color:#0f172a; background:transparent; }"));
    cardVBox->addWidget(studioTitle);

    auto* form = new QFormLayout();
    form->setSpacing(9);

    writeTitleInput_ = new QLineEdit();
    writeTitleInput_->setPlaceholderText("例如：北邮沙河校区春日骑行日记");
    writeTitleInput_->setMinimumHeight(34);
    form->addRow("日记标题:", writeTitleInput_);

    writeDestInput_ = new QLineEdit();
    writeDestInput_->setPlaceholderText("例如：北京邮电大学");
    writeDestInput_->setMinimumHeight(34);
    form->addRow("旅游目的地:", writeDestInput_);

    writeTagsInput_ = new QLineEdit();
    writeTagsInput_->setPlaceholderText("多个标签用逗号分隔，例如：校园,骑行,摄影");
    writeTagsInput_->setMinimumHeight(34);
    form->addRow("兴趣标签:", writeTagsInput_);

    compressAlgoCombo_ = new QComboBox();
    compressAlgoCombo_->addItems({"Huffman 无损压缩", "LZ77 滑动窗口无损压缩"});
    compressAlgoCombo_->setMinimumHeight(34);
    form->addRow("持久化压缩算法:", compressAlgoCombo_);

    writeContentEdit_ = new QTextEdit();
    writeContentEdit_->setPlaceholderText("写下你的游览路线、风景感受、美食推荐...");
    writeContentEdit_->setMinimumHeight(190);
    form->addRow("日记正文:", writeContentEdit_);

    auto* mediaRow = new QHBoxLayout();
    auto* addImgBtn = new QPushButton("添加照片");
    addImgBtn->setProperty("role", "secondary");
    addImgBtn->setCursor(Qt::PointingHandCursor);
    auto* addVidBtn = new QPushButton("添加视频");
    addVidBtn->setProperty("role", "secondary");
    addVidBtn->setCursor(Qt::PointingHandCursor);
    connect(addImgBtn, &QPushButton::clicked, this, &DiaryMainWindow::onAddImage);
    connect(addVidBtn, &QPushButton::clicked, this, &DiaryMainWindow::onAddVideo);
    mediaRow->addWidget(addImgBtn);
    mediaRow->addWidget(addVidBtn);
    mediaRow->addStretch();
    form->addRow("多媒体附件:", mediaRow);

    mediaList_ = new QListWidget();
    mediaList_->setMaximumHeight(86);
    form->addRow("已添加媒体:", mediaList_);
    cardVBox->addLayout(form);

    auto* actionRow = new QHBoxLayout();
    actionRow->setSpacing(10);
    auto* previewBtn = new QPushButton("对比 Huffman vs LZ77 压缩效果");
    previewBtn->setProperty("role", "secondary");
    previewBtn->setMinimumHeight(36);
    previewBtn->setCursor(Qt::PointingHandCursor);
    auto* publishBtn = new QPushButton("✦ 发布并无损压缩保存");
    publishBtn->setMinimumHeight(36);
    publishBtn->setCursor(Qt::PointingHandCursor);
    connect(previewBtn, &QPushButton::clicked, this, &DiaryMainWindow::onPreviewCompression);
    connect(publishBtn, &QPushButton::clicked, this, &DiaryMainWindow::onPublishDiary);
    actionRow->addWidget(previewBtn);
    actionRow->addWidget(publishBtn);
    actionRow->addStretch();
    cardVBox->addLayout(actionRow);

    compressionPreviewLabel_ = new QLabel("提示：点击“对比压缩效果”可实时查看两种自研无损压缩算法的字节数、压缩率与无损校验结果。");
    compressionPreviewLabel_->setWordWrap(true);
    ThemeManager::instance().setSheet(
        compressionPreviewLabel_,
        QStringLiteral("QLabel { background:#f8fafc; border:1px solid #e2e8f0; border-radius:10px;"
                       "padding:10px 12px; color:#334155; font-size:12.5px; }"));
    cardVBox->addWidget(compressionPreviewLabel_);

    layout->addWidget(studioCard);
    layout->addStretch();

    return page;
}

QWidget* DiaryMainWindow::createAigcTab() {
    aigcStudio_ = new AigcStudioWidget(this);
    aigcStudio_->setDiaryProvider([this]() { return diaryService_.getAllDiaries(); });
    return aigcStudio_;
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
            ThemeManager::instance().setSheet(
                pill,
                QStringLiteral(
                    "QPushButton#CategoryPill { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
                    "stop:0 #1d4ed8, stop:1 #2563eb); color:#ffffff; border:none;"
                    "min-height:28px; max-height:28px; border-radius:14px;"
                    "padding:0px 15px; font-size:12px; font-weight:700; }"));
        } else {
            ThemeManager::instance().setSheet(
                pill,
                QStringLiteral(
                    "QPushButton#CategoryPill { background:#ffffff; color:#334155;"
                    "border:1px solid #d8e0ec; min-height:28px; max-height:28px;"
                    "border-radius:14px; padding:0px 14px; font-size:12px; font-weight:600; }"
                    "QPushButton#CategoryPill:hover { background:#eff6ff; color:#1d4ed8;"
                    "border:1px solid #93c5fd; }"));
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
        auto* card = new DiaryFeedCardWidget(e, i == 0,
                                             makeCircularAvatarPixmap(QString::fromStdString(e.authorName),
                                                                      customAvatar, 20));
        const int cardH = (QString::fromStdString(e.title).size() > 16) ? 132 : 112;
        item->setSizeHint(QSize(0, cardH));
        diaryFeedList_->addItem(item);
        diaryFeedList_->setItemWidget(item, card);
    }

    statusBadge_->setText(QString("📚 %1 篇真实游记").arg(diaryService_.count()));
    if (!entries.empty()) {
        diaryFeedList_->setCurrentRow(0);
        selectedDiaryId_ = entries[0].id;
        showDiaryDetail(entries[0], false);
    } else {
        selectedDiaryId_ = -1;
        showEmptyDetail(QStringLiteral("未找到匹配的游记攻略，试试点击「重置」或切换上方分类标签。"));
    }
}

void DiaryMainWindow::showEmptyDetail(const QString& message) {
    if (detailScrollArea_ == nullptr) return;
    commentButtons_.clear();
    auto* wrap = new QWidget();
    wrap->setStyleSheet(QStringLiteral("background:transparent;"));
    auto* lay = new QVBoxLayout(wrap);
    lay->setContentsMargins(28, 48, 28, 48);
    auto* lbl = new QLabel(message, wrap);
    lbl->setAlignment(Qt::AlignCenter);
    lbl->setWordWrap(true);
    ThemeManager::instance().setSheet(
        lbl, QStringLiteral("QLabel { color:#64748b; font-size:14px; background:transparent; }"));
    lay->addWidget(lbl);
    lay->addStretch(1);
    detailContent_ = wrap;
    detailScrollArea_->setWidget(wrap);
}

void DiaryMainWindow::showDiaryDetail(const DiaryEntry& e, bool animate) {
    if (detailScrollArea_ == nullptr) return;
    const DiaryMoodPalette mood = diaryMoodFor(e);

    auto* container = new QWidget();
    container->setStyleSheet(QStringLiteral("background:transparent;"));
    auto* vbox = new QVBoxLayout(container);
    vbox->setContentsMargins(16, 10, 16, 14);
    vbox->setSpacing(8);

    // 1. 主题色艺术杂志横幅
    const QString authorQt = QString::fromStdString(e.authorName);
    const QString customAvatar =
        (session_ != nullptr && e.authorUid > 0) ? session_->avatarPathFor(e.authorUid) : QString();
    const QString ipBadge = formatIpBadge(e.ipLocation);
    const QString sourceBadge = e.sourceInfo.empty()
                                    ? QStringLiteral("本站游客原创分享")
                                    : QString::fromStdString(e.sourceInfo);
    auto* hero = new DiaryHeroBanner(e, makeCircularAvatarPixmap(authorQt, customAvatar, 26),
                                     ipBadge, sourceBadge, container);
    vbox->addWidget(hero);

    // 2. 主题标签胶囊行
    if (!e.tags.empty()) {
        auto* tagRow = new QHBoxLayout();
        tagRow->setContentsMargins(2, 0, 2, 0);
        tagRow->setSpacing(7);
        for (const auto& t : e.tags) {
            auto* tagChip = new QLabel(QStringLiteral("# ") + QString::fromStdString(t), container);
            ThemeManager::instance().setSheet(
                tagChip,
                QStringLiteral("QLabel { background:%1; color:%2; padding:3px 11px; border-radius:11px;"
                               "font-size:12px; font-weight:700; }")
                    .arg(mood.tagBg.name(), mood.tagFg.name()));
            tagRow->addWidget(tagChip);
        }
        tagRow->addStretch(1);
        vbox->addLayout(tagRow);
    }

    // 3. 清雅宣纸正文卡片（浅色清润近白、深色通透石板蓝灰）
    auto* paper = new QFrame(container);
    paper->setObjectName(QStringLiteral("DiaryArticlePaper"));
    ThemeManager::instance().setSheet(
        paper,
        QStringLiteral("QFrame#DiaryArticlePaper { background:#fcfcfd; border:1px solid #e6ebf2;"
                       "border-radius:14px; }"));
    auto* paperLay = new QVBoxLayout(paper);
    paperLay->setContentsMargins(16, 10, 16, 10);
    paperLay->setSpacing(6);

    // 顶部细雅主题装饰短线（杂志卷首气息）
    auto* accentRule = new QFrame(paper);
    accentRule->setFixedSize(44, 3);
    accentRule->setStyleSheet(
        QStringLiteral("background:%1; border-radius:1.5px; border:none;").arg(mood.accent.name()));
    paperLay->addWidget(accentRule);

    auto* bodyLbl = new QLabel(paper);
    bodyLbl->setWordWrap(true);
    bodyLbl->setTextFormat(Qt::RichText);
    bodyLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    const QString bodyHtml =
        QStringLiteral("<div style='font-size:13px; color:#1e293b;'>%1</div>")
            .arg(formatArticleBodyHtml(e.content));
    bodyLbl->setText(ThemeManager::rewriteColors(bodyHtml, ThemeManager::instance().isDark()));
    bodyLbl->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
    paperLay->addWidget(bodyLbl);
    vbox->addWidget(paper);

    // 4. 多媒体附件卡片（支持图片缩略图预览/放大查看，视频内置播放与外部打开）
    if (!e.imagePaths.empty() || !e.videoPaths.empty()) {
        auto* mediaCard = new QFrame(container);
        ThemeManager::instance().setSheet(
            mediaCard,
            QStringLiteral("QFrame { background:#f8fafc; border:1px solid #e2e8f0; border-radius:12px; }"));
        auto* mLay = new QVBoxLayout(mediaCard);
        mLay->setContentsMargins(14, 11, 14, 11);
        mLay->setSpacing(8);
        auto* mTitle = new QLabel(QStringLiteral("多媒体附件"), mediaCard);
        ThemeManager::instance().setSheet(
            mTitle, QStringLiteral("QLabel { font-size:12.5px; font-weight:800; color:#0f172a; background:transparent; }"));
        mLay->addWidget(mTitle);

        for (const auto& img : e.imagePaths) {
            const QString imgPath = QString::fromStdString(img);
            const QFileInfo fi(imgPath);
            auto* rowFrame = new QFrame(mediaCard);
            ThemeManager::instance().setSheet(
                rowFrame,
                QStringLiteral("QFrame { background:#ffffff; border:1px solid #e2e8f0; border-radius:10px; }"));
            auto* rowLay = new QVBoxLayout(rowFrame);
            rowLay->setContentsMargins(10, 8, 10, 8);
            rowLay->setSpacing(6);

            const bool exists = fi.exists() && fi.isFile();
            if (exists) {
                QPixmap px(imgPath);
                if (!px.isNull()) {
                    auto* thumb = new QLabel(rowFrame);
                    thumb->setPixmap(px.scaled(320, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                    thumb->setStyleSheet(QStringLiteral("background:transparent; border:none;"));
                    rowLay->addWidget(thumb);
                }
            }
            auto* metaRow = new QHBoxLayout();
            auto* lbl = new QLabel(
                exists ? QStringLiteral("照片：%1").arg(fi.fileName())
                       : QStringLiteral("照片：%1（本地文件不存在或已移动）").arg(imgPath),
                rowFrame);
            ThemeManager::instance().setSheet(
                lbl, QStringLiteral("QLabel { font-size:12px; color:#334155; background:transparent; }"));
            metaRow->addWidget(lbl, 1);
            if (exists) {
                auto* previewBtn = new QPushButton(QStringLiteral("查看大图"), rowFrame);
                previewBtn->setCursor(Qt::PointingHandCursor);
                previewBtn->setProperty("role", "secondary");
                connect(previewBtn, &QPushButton::clicked, this, [this, imgPath, fi]() {
                    QDialog dlg(this);
                    dlg.setWindowTitle(QStringLiteral("照片预览 · %1").arg(fi.fileName()));
                    dlg.resize(780, 560);
                    auto* dl = new QVBoxLayout(&dlg);
                    auto* pic = new QLabel(&dlg);
                    pic->setAlignment(Qt::AlignCenter);
                    const QPixmap full(imgPath);
                    if (!full.isNull()) {
                        pic->setPixmap(full.scaled(740, 500, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                    } else {
                        pic->setText(QStringLiteral("无法解码该图片文件"));
                    }
                    dl->addWidget(pic, 1);
                    dlg.exec();
                });
                auto* openBtn = new QPushButton(QStringLiteral("打开"), rowFrame);
                openBtn->setCursor(Qt::PointingHandCursor);
                openBtn->setProperty("role", "secondary");
                connect(openBtn, &QPushButton::clicked, this, [imgPath]() {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(imgPath));
                });
                metaRow->addWidget(previewBtn);
                metaRow->addWidget(openBtn);
            }
            rowLay->addLayout(metaRow);
            mLay->addWidget(rowFrame);
        }

        for (const auto& vid : e.videoPaths) {
            const QString vidPath = QString::fromStdString(vid);
            const QFileInfo fi(vidPath);
            const bool isUrl = vidPath.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
                               vidPath.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
            const bool exists = isUrl || (fi.exists() && fi.isFile());

            auto* rowFrame = new QFrame(mediaCard);
            ThemeManager::instance().setSheet(
                rowFrame,
                QStringLiteral("QFrame { background:#ffffff; border:1px solid #e2e8f0; border-radius:10px; }"));
            auto* rowLay = new QHBoxLayout(rowFrame);
            rowLay->setContentsMargins(10, 8, 10, 8);
            rowLay->setSpacing(8);

            auto* lbl = new QLabel(
                exists ? QStringLiteral("视频：%1").arg(isUrl ? vidPath : fi.fileName())
                       : QStringLiteral("视频：%1（本地文件不存在或已移动）").arg(vidPath),
                rowFrame);
            ThemeManager::instance().setSheet(
                lbl, QStringLiteral("QLabel { font-size:12px; color:#334155; background:transparent; }"));
            rowLay->addWidget(lbl, 1);

            if (exists) {
#ifdef HAVE_QT_MULTIMEDIA
                auto* playBtn = new QPushButton(QStringLiteral("内置播放"), rowFrame);
                playBtn->setCursor(Qt::PointingHandCursor);
                connect(playBtn, &QPushButton::clicked, this, [this, vidPath, fi, isUrl]() {
                    QDialog dlg(this);
                    dlg.setWindowTitle(QStringLiteral("视频播放 · %1").arg(isUrl ? vidPath : fi.fileName()));
                    dlg.resize(760, 500);
                    auto* dl = new QVBoxLayout(&dlg);
                    auto* videoWidget = new QVideoWidget(&dlg);
                    videoWidget->setMinimumHeight(380);
                    auto* player = new QMediaPlayer(&dlg);
                    auto* audio = new QAudioOutput(&dlg);
                    audio->setVolume(0.8f);
                    player->setAudioOutput(audio);
                    player->setVideoOutput(videoWidget);
                    player->setSource(isUrl ? QUrl(vidPath) : QUrl::fromLocalFile(vidPath));
                    dl->addWidget(videoWidget, 1);

                    auto* slider = new QSlider(Qt::Horizontal, &dlg);
                    slider->setRange(0, 0);
                    dl->addWidget(slider);

                    auto* ctrlRow = new QHBoxLayout();
                    auto* toggleBtn = new QPushButton(QStringLiteral("暂停"), &dlg);
                    toggleBtn->setCursor(Qt::PointingHandCursor);
                    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), &dlg);
                    closeBtn->setProperty("role", "secondary");
                    closeBtn->setCursor(Qt::PointingHandCursor);
                    ctrlRow->addWidget(toggleBtn);
                    ctrlRow->addStretch(1);
                    ctrlRow->addWidget(closeBtn);
                    dl->addLayout(ctrlRow);

                    QObject::connect(player, &QMediaPlayer::durationChanged, slider,
                                     [slider](qint64 dur) { slider->setRange(0, static_cast<int>(dur)); });
                    QObject::connect(player, &QMediaPlayer::positionChanged, slider,
                                     [slider](qint64 pos) {
                                         if (!slider->isSliderDown()) slider->setValue(static_cast<int>(pos));
                                     });
                    QObject::connect(slider, &QSlider::sliderMoved, player,
                                     [player](int pos) { player->setPosition(pos); });
                    QObject::connect(toggleBtn, &QPushButton::clicked, &dlg, [player, toggleBtn]() {
                        if (player->playbackState() == QMediaPlayer::PlayingState) {
                            player->pause();
                            toggleBtn->setText(QStringLiteral("继续播放"));
                        } else {
                            player->play();
                            toggleBtn->setText(QStringLiteral("暂停"));
                        }
                    });
                    QObject::connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
                    player->play();
                    dlg.exec();
                    player->stop();
                });
                rowLay->addWidget(playBtn);
#endif
                auto* openBtn = new QPushButton(QStringLiteral("外部打开"), rowFrame);
                openBtn->setCursor(Qt::PointingHandCursor);
                openBtn->setProperty("role", "secondary");
                connect(openBtn, &QPushButton::clicked, this, [vidPath, isUrl]() {
                    QDesktopServices::openUrl(isUrl ? QUrl(vidPath) : QUrl::fromLocalFile(vidPath));
                });
                rowLay->addWidget(openBtn);
            }
            mLay->addWidget(rowFrame);
        }
        vbox->addWidget(mediaCard);
    }

    // 5. 互动评价与楼中楼回复区
    vbox->addWidget(buildCommentsSection(e));

    // 6. 自研无损压缩存档徽章卡片
    auto* compCard = new QFrame(container);
    ThemeManager::instance().setSheet(
        compCard,
        QStringLiteral("QFrame { background:#f8fafc; border:1px solid #e6ebf2; border-radius:12px; }"));
    auto* compLay = new QVBoxLayout(compCard);
    compLay->setContentsMargins(14, 10, 14, 11);
    compLay->setSpacing(7);

    auto* compRow = new QHBoxLayout();
    compRow->setSpacing(8);
    auto* compTitle = new QLabel(
        QStringLiteral("自研无损压缩存档 · %1").arg(QString::fromStdString(compressionAlgoName(e.compressionAlgo))),
        compCard);
    ThemeManager::instance().setSheet(
        compTitle, QStringLiteral("QLabel { font-size:12px; font-weight:700; color:#334155; background:transparent; }"));
    compRow->addWidget(compTitle);
    compRow->addStretch(1);
    auto* compStat = new QLabel(
        QStringLiteral("%1 B → %2 B（压缩比 %3%）")
            .arg(e.originalContentBytes)
            .arg(e.compressedContentBytes)
            .arg(QString::number(e.compressionRatio() * 100.0, 'f', 1)),
        compCard);
    ThemeManager::instance().setSheet(
        compStat, QStringLiteral("QLabel { font-size:11.5px; font-weight:600; color:#64748b; background:transparent; }"));
    compRow->addWidget(compStat);
    compLay->addLayout(compRow);

    compLay->addWidget(new EditorialProgressBar(e.compressionRatio(), mood.accent, compCard));
    vbox->addWidget(compCard);
    vbox->addStretch(1);

    detailContent_ = container;
    detailScrollArea_->setWidget(container);
    if (animate) {
        motion::fadeIn(container);
    }
}

void DiaryMainWindow::applyTheme() {
    refreshDetailKeepingScroll();
    updateCategoryPillStyles();
}

void DiaryMainWindow::onRefreshRecommend() {
    auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    auto interests = splitTags(currentInterestTags_);
    const size_t total = diaryService_.count();
    auto list = diaryService_.recommendTopK(total, mode, interests);

    // 常规浏览（含「全部」及各分类标签）展示当前分类下的全部帖子，不做 Top-K 截断；
    // Top-K 截断仅在高级算法抽屉显式点击「最小堆 Top-K 推荐」时生效。
    std::vector<DiaryEntry> filtered;
    filtered.reserve(list.size());
    for (const auto& e : list) {
        if (matchesDiaryCategory(e, activeCategory_)) {
            filtered.push_back(e);
        }
    }
    populateDiaryFeed(filtered);
    if (activeCategory_ == QStringLiteral("全部")) {
        searchStatsLabel_->setText(
            QStringLiteral("分类「全部」· 共展示全部 %1 篇游记").arg(filtered.size()));
    } else {
        searchStatsLabel_->setText(QStringLiteral("分类「%1」· 展示 %2 / %3 篇游记")
                                       .arg(activeCategory_)
                                       .arg(filtered.size())
                                       .arg(total));
    }
}

void DiaryMainWindow::onTopKRecommend() {
    auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    auto interests = splitTags(currentInterestTags_);
    const size_t total = diaryService_.count();
    const size_t k = static_cast<size_t>(topKSpin_ ? topKSpin_->value() : 30);
    auto list = diaryService_.recommendTopK(std::max(k, total), mode, interests);

    std::vector<DiaryEntry> filtered;
    filtered.reserve(std::min(k, list.size()));
    for (const auto& e : list) {
        if (matchesDiaryCategory(e, activeCategory_)) {
            filtered.push_back(e);
            if (filtered.size() >= k) break;
        }
    }
    populateDiaryFeed(filtered);
    searchStatsLabel_->setText(QStringLiteral("最小堆 Top-%1 推荐（%2 · 展示 %3 / %4 篇）")
                                   .arg(k)
                                   .arg(activeCategory_)
                                   .arg(filtered.size())
                                   .arg(total));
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

    // 刷新所有艺术卡片的选中高亮态
    for (int i = 0; i < diaryFeedList_->count(); ++i) {
        if (auto* card = qobject_cast<DiaryFeedCardWidget*>(
                diaryFeedList_->itemWidget(diaryFeedList_->item(i)))) {
            card->setSelected(i == row);
        }
    }

    int id = currentDisplayed_[static_cast<size_t>(row)].id;
    diaryService_.recordView(id);
    if (const DiaryEntry* updated = diaryService_.getById(id)) {
        selectedDiaryId_ = id;
        currentDisplayed_[static_cast<size_t>(row)] = *updated;
        if (auto* card = qobject_cast<DiaryFeedCardWidget*>(
                diaryFeedList_->itemWidget(diaryFeedList_->item(row)))) {
            card->updateViews(updated->views);
        }
        setReplyTarget(0, QString());
        showDiaryDetail(*updated, true);
        if (detailScrollArea_ != nullptr && detailScrollArea_->verticalScrollBar() != nullptr) {
            detailScrollArea_->verticalScrollBar()->setValue(0);
        }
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
    const double score = (starRatingBar_ != nullptr) ? starRatingBar_->rating() : 5.0;
    const QString commentText = commentInput_ ? commentInput_->text().trimmed() : QString();
    // 处于回复模式时，这条内容是回复而不是新点评：不参与评分
    const int replyTo = replyTargetId_;
    const bool isReply = replyTo != 0;

    if (commentText.isEmpty() && isReply) {
        motion::showToast(this, QStringLiteral("回复内容不能为空"), motion::ToastTone::Info);
        return;
    }

    // 服务器模式下评分/点评要带 token，先确保已登录
    QString commentAuthor = !selectedUserName_.isEmpty() ? selectedUserName_ : QStringLiteral("游客");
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
                showDiaryDetail(*latest, false);
                if (!commentText.isEmpty() && detailScrollArea_ != nullptr) {
                    QTimer::singleShot(0, this, [this]() {
                        if (detailScrollArea_ != nullptr) {
                            if (QScrollBar* sb = detailScrollArea_->verticalScrollBar()) {
                                sb->setValue(sb->maximum());
                            }
                        }
                    });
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

std::vector<DiaryEntry> DiaryMainWindow::listLocalDiariesByAuthor(
    int authorUid, const QString& authorName) const {
    std::vector<DiaryEntry> mine;
    const std::string nameStd = authorName.trimmed().toStdString();
    const std::string uidStd = authorUid > 0 ? std::to_string(authorUid) : std::string();
    for (const auto& d : diaryService_.getAllDiaries()) {
        const bool matchUid =
            (authorUid > 0 && (d.authorUid == authorUid || (!uidStd.empty() && d.authorId == uidStd)));
        const bool matchName = (!nameStd.empty() && (d.authorName == nameStd || d.authorId == nameStd));
        if (matchUid || matchName) {
            mine.push_back(d);
        }
    }
    return mine;
}

bool DiaryMainWindow::deleteLocalDiaryByAuthor(int diaryId, int authorUid,
                                               const QString& authorName) {
    const DiaryEntry* cur = diaryService_.getById(diaryId);
    if (cur == nullptr) return false;
    const std::string nameStd = authorName.trimmed().toStdString();
    const std::string uidStd = authorUid > 0 ? std::to_string(authorUid) : std::string();
    const bool matchUid =
        (authorUid > 0 && (cur->authorUid == authorUid || (!uidStd.empty() && cur->authorId == uidStd)));
    const bool matchName = (!nameStd.empty() && (cur->authorName == nameStd || cur->authorId == nameStd));
    if (!matchUid && !matchName) return false;

    if (!diaryService_.removeDiary(diaryId)) return false;
    saveRepository();
    if (selectedDiaryId_ == diaryId) selectedDiaryId_ = -1;
    onRefreshRecommend();
    refreshAigcDiarySelector();
    return true;
}

bool DiaryMainWindow::focusDiaryById(int diaryId) {
    if (diaryId <= 0) return false;
    if (mainTabs_ != nullptr) mainTabs_->setCurrentIndex(0);
    auto findRow = [this, diaryId]() -> int {
        for (int i = 0; i < static_cast<int>(currentDisplayed_.size()); ++i) {
            if (currentDisplayed_[static_cast<size_t>(i)].id == diaryId) return i;
        }
        return -1;
    };
    int row = findRow();
    if (row < 0) {
        if (unifiedSearchInput_ != nullptr) unifiedSearchInput_->clear();
        activeCategory_ = QStringLiteral("全部");
        updateCategoryPillStyles();
        onRefreshRecommend();
        row = findRow();
    }
    if (row < 0) return false;
    if (diaryFeedList_ != nullptr) {
        diaryFeedList_->setCurrentRow(row);
    }
    onDiaryRowChanged(row);
    return true;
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
    QString authorName = !selectedUserName_.isEmpty() ? selectedUserName_ : QStringLiteral("游客");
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
    activeCategory_ = QStringLiteral("全部");
    updateCategoryPillStyles();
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
    if (aigcStudio_) aigcStudio_->refreshDiaryOptions();
}

void DiaryMainWindow::syncAigcConfigFromSaved() {
    if (aigcStudio_) aigcStudio_->syncConfigFromSaved();
}

void DiaryMainWindow::runAigcDemo() {
    if (mainTabs_) mainTabs_->setCurrentIndex(2);
    if (aigcStudio_) aigcStudio_->runDemo();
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
