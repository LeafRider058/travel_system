// src/ui/remote_store.h
// 服务器持久化客户端（Qt 6 / QtNetwork）
//
// 为什么放在 ui 层：`ts_core` / `ts_recommend_core` / `travel_diary_core` 是纯 C++17、
// 不依赖 Qt 的算法库，单元测试直接链接它们。把 HTTP 客户端塞进核心库会污染这条边界，
// 因此网络层单独放在 UI 目标里，只做「搬运」：把内存里的 UserService / DiaryService
// 数据与服务器 JSON 互转，不参与任何排序、检索、压缩算法。
//
// 设计原则（离线优先）：
//   1. 服务器可用时，账号、兴趣画像、收藏、足迹、日记以服务器为准；
//   2. 服务器不可用时，自动退回本地文件（data/users/users.csv、data/diaries.tdat），
//      保证 `--module=`、`--demo`、`--shot` 等既有行为在断网环境不退化；
//   3. 459 条景点目录与路网拓扑属于只读静态数据，仍随客户端分发，不经过网络。
//
// 配置：config/server.json（缺失时自动生成）：
//   { "baseUrl": "http://47.93.87.66:8710", "enabled": true, "timeoutMs": 8000 }
// 命令行 --server=<url> 优先级最高，其次环境变量 TS_SERVER_URL。
#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QStringList>
#include <QVector>

#include <vector>

#include "common/diary_types.h"

namespace travel::net {

struct RemoteConfig {
    QString baseUrl = QStringLiteral("http://47.93.87.66:8710");
    bool enabled = true;
    int timeoutMs = 8000;

    static RemoteConfig load();  // config/server.json + TS_SERVER_URL + --server 覆盖
    bool save(QString* error = nullptr) const;

    bool isConfigured() const { return enabled && !baseUrl.isEmpty(); }
};

struct RemoteUserInfo {
    int uid = -1;
    QString name;
    QString role = QStringLiteral("user");      // user / admin
    QString status = QStringLiteral("active");  // active / muted / banned
    QString banReason;
    qint64 banUntil = 0;
    qint64 createdAt = 0;
    qint64 lastLoginAt = 0;
    QStringList interests;
    QVector<int> favorites;
    QVector<int> history;
};

// 列表页用的公开摘要：不含收藏/足迹明细，只有计数
struct RemoteUserSummary {
    int uid = -1;
    QString name;
    QString role = QStringLiteral("user");      // user / admin
    QString status = QStringLiteral("active");  // active / muted / banned
    QString banReason;
    qint64 banUntil = 0;
    qint64 createdAt = 0;
    qint64 lastLoginAt = 0;
    QStringList interests;
    int favoriteCount = 0;
    int historyCount = 0;
    int diaryCount = 0;
    int commentCount = 0;
};

// ---- 管理员后台模型 ----
struct AdminDashboardSummary {
    int totalUsers = 0;
    int activeUsers = 0;
    int adminUsers = 0;
    int bannedUsers = 0;
    int mutedUsers = 0;
    int totalDiaries = 0;
    int totalComments = 0;
    int hiddenComments = 0;
    int bannedWordsCount = 0;
    int bannedWordHits = 0;
};

struct AdminUserDiaryItem {
    int id = 0;
    QString title;
    QString destination;
    int views = 0;
    double avgRating = 0.0;
    qint64 createdAt = 0;
};

struct AdminUserCommentItem {
    int id = 0;
    int diaryId = 0;
    QString diaryTitle;
    QString content;
    double rating = 0.0;
    QString date;
    qint64 createdAt = 0;
    QString status = QStringLiteral("normal");
    QString moderationReason;
    int parentId = 0;
};

struct AdminUserDetail {
    RemoteUserInfo profile;
    QVector<AdminUserDiaryItem> diaries;
    QVector<AdminUserCommentItem> comments;
};

struct AdminDiaryItem {
    int id = 0;
    QString title;
    QString authorName;
    QString destination;
    int views = 0;
    double avgRating = 0.0;
    int ratingCount = 0;
    int commentCount = 0;
    int hiddenCommentCount = 0;
    qint64 createdAt = 0;
    QString contentPreview;
};

struct AdminCommentItem {
    int id = 0;
    int diaryId = 0;
    QString diaryTitle;
    QString destination;
    int parentId = 0;
    QString author;
    int authorUid = 0;
    QString authorStatus = QStringLiteral("active");
    double rating = 0.0;
    QString content;
    QString source;
    QString date;
    qint64 createdAt = 0;
    QString status = QStringLiteral("normal");  // normal / hidden
    QString moderationReason;
    QString moderatedBy;
    qint64 moderatedAt = 0;
    int likes = 0;
    int dislikes = 0;
    QStringList matchedBannedWords;
};

struct AdminBannedWord {
    int id = 0;
    QString word;
    QString mode = QStringLiteral("block");  // block / mask
    QString category;
    int hitCount = 0;
    QString createdBy;
    qint64 createdAt = 0;
};

struct AdminAuditLogItem {
    int id = 0;
    int adminUid = 0;
    QString adminName;
    QString action;
    QString targetType;
    QString targetId;
    QString detail;
    qint64 createdAt = 0;
};

struct AdminScanResult {
    int scanned = 0;
    int matchedCount = 0;
    int affectedCount = 0;
};

struct AdminModerateTestResult {
    bool blocked = false;
    bool filtered = false;
    QStringList blockedWords;
    QStringList maskedWords;
    QString filteredText;
};

// ---- 实时同步版本号 & 用户互通平台模型 ----
struct SyncVersionInfo {
    qint64 usersRev = 0;
    qint64 diariesRev = 0;
    qint64 commentsRev = 0;
    qint64 bannedWordsRev = 0;
    qint64 messagesRev = 0;
    qint64 serverTime = 0;
};

struct ServerInfo {
    QString version;
    int port = 8710;
    QString localUrl;
    QStringList lanUrls;
};

struct CommunityUserItem {
    int uid = 0;
    QString name;
    QString role = QStringLiteral("user");
    QString status = QStringLiteral("active");
    QStringList interests;
    int followerCount = 0;
    int followingCount = 0;
    int diaryCount = 0;
    int commentCount = 0;
    int favoriteCount = 0;
    bool isFollowing = false;
    bool isMe = false;
    qint64 lastLoginAt = 0;
};

struct CommunityUserProfile {
    int uid = 0;
    QString name;
    QString role = QStringLiteral("user");
    QString status = QStringLiteral("active");
    QStringList interests;
    int followerCount = 0;
    int followingCount = 0;
    bool isFollowing = false;
    QVector<AdminUserDiaryItem> diaries;
    QVector<AdminUserCommentItem> comments;
};

struct ConversationItem {
    int peerUid = 0;
    QString peerName;
    QString peerRole;
    QString peerStatus;
    QString lastMessage;
    qint64 lastTime = 0;
    int unreadCount = 0;
};

struct DirectMessageItem {
    int id = 0;
    int senderUid = 0;
    QString senderName;
    int receiverUid = 0;
    QString content;
    bool isRead = false;
    bool isMine = false;
    qint64 createdAt = 0;
};

class RemoteStore {
public:
    explicit RemoteStore(RemoteConfig config = RemoteConfig::load());

    const RemoteConfig& config() const { return config_; }
    void setConfig(const RemoteConfig& config) { config_ = config; }

    // 全局覆盖（main.cpp 解析 --server 后调用，先于任何窗口构造）
    static void setGlobalOverride(const QString& baseUrl);
    static QString globalOverride();

    // 探活：GET /api/health。失败时 error 给出可读原因（含主机与错误串）。
    bool probe(QString* error = nullptr);

    // ---- 账号 ----
    bool registerUser(const QString& name, const QString& password, int* uid, QString* error = nullptr);
    bool login(const QString& name, const QString& password, int* uid, QString* error = nullptr);
    bool listUsers(QVector<RemoteUserSummary>* out, QString* error = nullptr);
    bool fetchUser(int uid, RemoteUserInfo* out, QString* error = nullptr);

    // ---- 用户数据（需要该用户自己的 token）----
    bool pushInterests(int uid, const QStringList& tags, QString* error = nullptr);
    bool pushFavorite(int uid, int poiUid, bool on, QString* error = nullptr);
    bool pushVisit(int uid, int poiUid, QString* error = nullptr);
    bool uploadAvatar(int uid, const QByteArray& pngBytes, QString* error = nullptr);
    bool deleteAvatar(int uid, QString* error = nullptr);

    // ---- 账号口令与管理员操作（需要登录令牌）----
    bool changePassword(int uid, const QString& oldPassword, const QString& newPassword,
                        QString* error = nullptr);
    bool resetPassword(int uid, const QString& newPassword, QString* error = nullptr);
    bool setRole(int uid, const QString& role, QString* error = nullptr);
    bool deleteUser(int uid, QString* error = nullptr);

    // ---- 日记（社区内容：读取公开，写入需要登录令牌）----
    bool fetchDiaries(std::vector<travel::DiaryEntry>* out, QString* error = nullptr);
    bool pushDiary(const travel::DiaryEntry& entry, int* outId, QString* error = nullptr,
                   bool* outFiltered = nullptr);
    bool deleteDiary(int diaryId, QString* error = nullptr);
    bool bumpViews(int diaryId, int* views, QString* error = nullptr);
    bool rateDiary(int diaryId, double score, QString* error = nullptr);
    bool addComment(int diaryId, const travel::DiaryComment& comment, QString* error = nullptr,
                    QString* outContent = nullptr, int* outCommentId = nullptr,
                    bool* outFiltered = nullptr, QString* outIpLocation = nullptr);
    // 给评论点赞/点踩。kind: 1 赞、-1 踩、0 取消。
    // 服务端保证一人一票、赞踩互斥，返回该评论最新计数与「我」的票。
    bool reactComment(int diaryId, int commentId, int kind, int* outLikes, int* outDislikes,
                      int* outMyReaction, QString* error = nullptr);

    // ---- 管理员后台接口（均需要管理员登录令牌，由 /api/admin/* 鉴权）----
    bool adminLogin(const QString& name, const QString& password, int* uid,
                    QString* error = nullptr);
    bool adminDashboard(AdminDashboardSummary* out, QString* error = nullptr);
    bool adminListUsers(QVector<RemoteUserSummary>* out, const QString& query = QString(),
                        const QString& status = QStringLiteral("all"),
                        const QString& role = QStringLiteral("all"),
                        QString* error = nullptr);
    bool adminFetchUserDetail(int uid, AdminUserDetail* out, QString* error = nullptr);
    bool adminBanUser(int uid, const QString& status, const QString& reason,
                      double durationHours = 0.0, QString* error = nullptr);
    bool adminListComments(QVector<AdminCommentItem>* out, const QString& query = QString(),
                           const QString& status = QStringLiteral("all"), int diaryId = 0,
                           QString* error = nullptr);
    bool adminListDiaries(QVector<AdminDiaryItem>* out, const QString& query = QString(),
                          QString* error = nullptr);
    bool adminDeleteDiary(int diaryId, QString* error = nullptr);
    bool adminSetCommentStatus(int commentId, const QString& status, const QString& reason,
                               QString* error = nullptr);
    bool adminDeleteComment(int commentId, int* outDeletedCount = nullptr,
                            QString* error = nullptr);
    bool adminScanComments(const QString& action, AdminScanResult* out = nullptr,
                           QString* error = nullptr);
    bool adminListBannedWords(QVector<AdminBannedWord>* out, QString* error = nullptr);
    bool adminAddBannedWords(const QStringList& words, const QString& mode,
                             const QString& category, int* outAdded = nullptr,
                             QString* error = nullptr);
    bool adminUpdateBannedWord(int wordId, const QString& mode, const QString& category,
                               QString* error = nullptr);
    bool adminDeleteBannedWord(int wordId, QString* error = nullptr);
    bool adminTestBannedWords(const QString& text, AdminModerateTestResult* out,
                              QString* error = nullptr);
    bool adminListLogs(QVector<AdminAuditLogItem>* out, int limit = 100,
                       const QString& action = QString(), QString* error = nullptr);

    // ---- 实时同步与旅友互通平台接口 ----
    bool fetchSyncVersion(SyncVersionInfo* out, QString* error = nullptr);
    bool fetchServerInfo(ServerInfo* out, QString* error = nullptr);
    bool fetchCommunityUsers(QVector<CommunityUserItem>* out, const QString& query = QString(),
                             QString* error = nullptr);
    bool fetchCommunityUserProfile(int uid, CommunityUserProfile* out, QString* error = nullptr);
    bool setFollowUser(int targetUid, bool follow, int* outFollowerCount = nullptr,
                       QString* error = nullptr);
    bool fetchConversations(QVector<ConversationItem>* out, QString* error = nullptr);
    bool fetchMessages(int peerUid, QVector<DirectMessageItem>* out, QString* error = nullptr);
    bool sendDirectMessage(int toUid, const QString& content, DirectMessageItem* out = nullptr,
                           bool* outFiltered = nullptr, QString* error = nullptr);

    // ---- 统计（迁移判定用）----
    bool stats(int* userCount, int* diaryCount, QString* error = nullptr);

    // 批量迁移：把本地 CSV / TDAT 推到服务器（幂等，uid 与 id 保持不变）
    bool importUsers(const QVector<QJsonObject>* users, int* imported, QString* error = nullptr);
    bool importDiaries(const std::vector<travel::DiaryEntry>& entries, int* imported,
                       QString* error = nullptr);
    // token 缓存：登录后按 uid 记录，供后续写操作使用
    QString tokenFor(int uid) const { return tokens_.value(uid); }
    void rememberToken(int uid, const QString& token) { tokens_.insert(uid, token); }
    void forgetToken(int uid) { tokens_.remove(uid); }

    // 当前会话用户：日记写操作（发布/评分/点评/删除）需要它来附带 Bearer 令牌。
    // login() / registerUser() 成功后会设置；selectSession() 用于切换已登录账号。
    int sessionUid() const { return sessionUid_; }
    void setSessionUid(int uid) { sessionUid_ = uid; }
    // 当前会话用户名。服务端只回「我投过什么票」这一位信息（myReaction），
    // 需要把它还原成本地那套「投票名单」表示，所以得知道我是谁。
    QString viewerName() const { return viewerName_; }
    void setViewerName(const QString& name) { viewerName_ = name; }

private:
    // authUid >= 0 时附带 `Authorization: Bearer <该用户的 token>`。
    bool request(const QByteArray& verb,
                 const QString& path,
                 const QByteArray& body,
                 int* status,
                 QByteArray* out,
                 QString* error,
                 int timeoutMs = -1,
                 int authUid = -1);

    RemoteConfig config_;
    QNetworkAccessManager manager_;
    QHash<int, QString> tokens_;
    int sessionUid_ = -1;
    QString viewerName_;
};

}  // namespace travel::net
