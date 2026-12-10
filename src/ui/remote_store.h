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
    QString role = QStringLiteral("user");  // user / admin
    QStringList interests;
    QVector<int> favorites;
    QVector<int> history;
};

// 列表页用的公开摘要：不含收藏/足迹明细，只有计数
struct RemoteUserSummary {
    int uid = -1;
    QString name;
    QString role = QStringLiteral("user");  // user / admin
    QStringList interests;
    int favoriteCount = 0;
    int historyCount = 0;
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

    // ---- 账号口令与管理员操作（需要登录令牌）----
    bool changePassword(int uid, const QString& oldPassword, const QString& newPassword,
                        QString* error = nullptr);
    bool resetPassword(int uid, const QString& newPassword, QString* error = nullptr);
    bool setRole(int uid, const QString& role, QString* error = nullptr);
    bool deleteUser(int uid, QString* error = nullptr);

    // ---- 日记（社区内容：读取公开，写入需要登录令牌）----
    bool fetchDiaries(std::vector<travel::DiaryEntry>* out, QString* error = nullptr);
    bool pushDiary(const travel::DiaryEntry& entry, int* outId, QString* error = nullptr);
    bool deleteDiary(int diaryId, QString* error = nullptr);
    bool bumpViews(int diaryId, int* views, QString* error = nullptr);
    bool rateDiary(int diaryId, double score, QString* error = nullptr);
    bool addComment(int diaryId, const travel::DiaryComment& comment, QString* error = nullptr);
    // 给评论点赞/点踩。kind: 1 赞、-1 踩、0 取消。
    // 服务端保证一人一票、赞踩互斥，返回该评论最新计数与「我」的票。
    bool reactComment(int diaryId, int commentId, int kind, int* outLikes, int* outDislikes,
                      int* outMyReaction, QString* error = nullptr);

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
