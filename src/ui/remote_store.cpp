// src/ui/remote_store.cpp
// 服务器持久化的 HTTP 客户端实现。
//
// 每类请求都用 QEventLoop 同步等待 finished 信号。这是 GUI 线程里的阻塞调用，
// 但每次调用都发生在用户点按钮之后、且设置了 8 秒超时（`timeoutMs`），
// 与仓库里既有的 map_view / aigc_animator 网络请求保持同一套风格，不引入新范式。
#include "remote_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <cstring>

namespace travel::net {
namespace {

QString g_overrideUrl;

QString configPath() {
    // 优先与可执行文件同级的 config/，其次当前工作目录的 config/
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString beside = appDir + QStringLiteral("/config/server.json");
    if (QFileInfo::exists(beside)) return beside;
    return QStringLiteral("config/server.json");
}

QString trimmed(const QString& text) { return text.trimmed(); }

QString extractServerError(const QByteArray& body, const QString& fallback) {
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    const QString msg = obj.value(QStringLiteral("error")).toString().trimmed();
    return msg.isEmpty() ? fallback : msg;
}

}  // namespace

// ---------------------------------------------------------------------------
// 配置
// ---------------------------------------------------------------------------
void RemoteStore::setGlobalOverride(const QString& baseUrl) { g_overrideUrl = trimmed(baseUrl); }

QString RemoteStore::globalOverride() { return g_overrideUrl; }

RemoteConfig RemoteConfig::load() {
    RemoteConfig cfg;

    QFile file(configPath());
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        file.close();
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            if (obj.contains("baseUrl")) cfg.baseUrl = obj.value("baseUrl").toString();
            if (obj.contains("enabled")) cfg.enabled = obj.value("enabled").toBool(true);
            if (obj.contains("timeoutMs")) cfg.timeoutMs = obj.value("timeoutMs").toInt(8000);
        }
    }

    const QString envUrl = trimmed(QProcessEnvironment::systemEnvironment().value("TS_SERVER_URL"));
    if (!envUrl.isEmpty()) {
        cfg.baseUrl = envUrl;
        cfg.enabled = true;
    }

    if (!g_overrideUrl.isEmpty()) {
        cfg.baseUrl = g_overrideUrl;
        cfg.enabled = true;
    }

    while (cfg.baseUrl.endsWith('/')) cfg.baseUrl.chop(1);
    if (cfg.timeoutMs < 500) cfg.timeoutMs = 500;
    return cfg;
}

bool RemoteConfig::save(QString* error) const {
    const QString path = configPath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject obj;
    obj.insert("baseUrl", baseUrl);
    obj.insert("enabled", enabled);
    obj.insert("timeoutMs", timeoutMs);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) *error = QStringLiteral("无法写入 %1").arg(path);
        return false;
    }
    file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error != nullptr) *error = QStringLiteral("提交 %1 失败").arg(path);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// 构造
// ---------------------------------------------------------------------------
RemoteStore::RemoteStore(RemoteConfig config) : config_(std::move(config)) {
    while (config_.baseUrl.endsWith('/')) config_.baseUrl.chop(1);
}

// ---------------------------------------------------------------------------
// 底层请求
// ---------------------------------------------------------------------------
bool RemoteStore::request(const QByteArray& verb,
                          const QString& path,
                          const QByteArray& body,
                          int* status,
                          QByteArray* out,
                          QString* error,
                          int timeoutMs,
                          int authUid) {
    if (status != nullptr) *status = 0;
    if (!config_.isConfigured()) {
        if (error != nullptr) *error = QStringLiteral("服务器地址未配置或已被禁用");
        return false;
    }

    const int budget = timeoutMs > 0 ? timeoutMs : config_.timeoutMs;
    QNetworkRequest req{QUrl(config_.baseUrl + path)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    if (authUid >= 0) {
        const QString token = tokens_.value(authUid);
        if (!token.isEmpty()) {
            req.setRawHeader("Authorization", "Bearer " + token.toLatin1());
        }
    }

    QNetworkReply* reply = nullptr;
    if (verb == "GET") {
        reply = manager_.get(req);
    } else if (verb == "POST") {
        reply = manager_.post(req, body);
    } else if (verb == "PUT") {
        reply = manager_.put(req, body);
    } else if (verb == "DELETE") {
        reply = manager_.deleteResource(req);
    } else {
        if (error != nullptr) *error = QStringLiteral("不支持的 HTTP 方法 %1").arg(QString::fromLatin1(verb));
        return false;
    }

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    bool timedOut = false;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(budget);
    if (!reply->isFinished()) loop.exec();
    timer.stop();

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != nullptr) *status = httpStatus;
    if (out != nullptr) *out = reply->readAll();

    // Qt 把 4xx/5xx 也算成 QNetworkReply 错误，但"拿到 HTTP 响应"和"没连上服务器"
    // 是两件不同的事：前者应该把状态码与 JSON 错误体交给调用方翻译成人话
    // （例如 401 → 用户名或密码错误），后者才需要报网络故障。
    const bool responded = !timedOut && httpStatus >= 100;
    const bool ok = responded || reply->error() == QNetworkReply::NoError;

    if (!ok && error != nullptr) {
        if (timedOut) {
            *error = QStringLiteral("连接 %1 超时（%2 ms）").arg(config_.baseUrl).arg(budget);
        } else {
            *error = QStringLiteral("%1：%2")
                         .arg(config_.baseUrl, reply->errorString());
        }
    }
    reply->deleteLater();
    return ok;
}

// ---------------------------------------------------------------------------
// 探活
// ---------------------------------------------------------------------------
bool RemoteStore::probe(QString* error) {
    // enabled=false 必须真的关掉联网，这是「配置」而不是「注释」。
    // 之前这个字段只是被读进 RemoteConfig 却没人用：probe 照样打 /api/health，
    // 于是把 enabled 改成 false 一点效果都没有（服务器可达时仍然走在线模式）。
    // 现在在这里短路：界面拿到 false 就回退本地 TDAT 归档。
    if (!config_.isConfigured()) {
        if (error != nullptr) {
            *error = config_.enabled ? QStringLiteral("未配置服务器地址")
                                     : QStringLiteral("已按 config/server.json 关闭联网（enabled=false）");
        }
        return false;
    }

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/health", QByteArray(), &status, &body, &err, 3000)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("健康检查返回 HTTP %1").arg(status);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// 账号
// ---------------------------------------------------------------------------
bool RemoteStore::registerUser(const QString& name, const QString& password, int* uid, QString* error) {
    QJsonObject payload;
    payload.insert("name", name);
    payload.insert("password", password);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/register", QJsonDocument(payload).toJson(QJsonDocument::Compact),
                 &status, &body, &err)) {
        if (error != nullptr) *error = err;
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (status != 200) {
        if (error != nullptr) *error = obj.value("error").toString(QStringLiteral("注册失败"));
        return false;
    }
    if (uid != nullptr) *uid = obj.value("uid").toInt(-1);
    const QString token = obj.value("token").toString();
    if (!token.isEmpty() && uid != nullptr) {
        tokens_.insert(*uid, token);
        sessionUid_ = *uid;  // 注册成功即视为已登录，日记写操作可直接带上令牌
    }
    return true;
}

bool RemoteStore::login(const QString& name, const QString& password, int* uid, QString* error) {
    QJsonObject payload;
    payload.insert("name", name);
    payload.insert("password", password);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/login", QJsonDocument(payload).toJson(QJsonDocument::Compact),
                 &status, &body, &err)) {
        if (error != nullptr) *error = err;
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (status != 200) {
        if (error != nullptr) *error = obj.value("error").toString(QStringLiteral("登录失败"));
        return false;
    }
    if (uid != nullptr) *uid = obj.value("uid").toInt(-1);
    const QString token = obj.value("token").toString();
    if (!token.isEmpty() && uid != nullptr) {
        tokens_.insert(*uid, token);
        sessionUid_ = *uid;  // 登录即成为当前会话用户
    }
    return true;
}

bool RemoteStore::listUsers(QVector<RemoteUserSummary>* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/users", QByteArray(), &status, &body, &err)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("列出用户失败（HTTP %1）").arg(status);
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray users = QJsonDocument::fromJson(body).object().value("users").toArray();
    for (const QJsonValue& value : users) {
        const QJsonObject item = value.toObject();
        RemoteUserSummary summary;
        summary.uid = item.value("uid").toInt(-1);
        summary.name = item.value("name").toString();
        summary.role = item.value("role").toString(QStringLiteral("user"));
        summary.status = item.value("status").toString(QStringLiteral("active"));
        summary.banReason = item.value("banReason").toString();
        summary.banUntil = static_cast<qint64>(item.value("banUntil").toDouble());
        summary.createdAt = static_cast<qint64>(item.value("createdAt").toDouble());
        summary.lastLoginAt = static_cast<qint64>(item.value("lastLoginAt").toDouble());
        for (const QJsonValue& tag : item.value("interests").toArray()) {
            summary.interests.append(tag.toString());
        }
        summary.favoriteCount = item.value("favoriteCount").toInt();
        summary.historyCount = item.value("historyCount").toInt();
        summary.diaryCount = item.value("diaryCount").toInt();
        summary.commentCount = item.value("commentCount").toInt();
        out->append(summary);
    }
    return true;
}

bool RemoteStore::fetchUser(int uid, RemoteUserInfo* out, QString* error) {
    if (!tokens_.contains(uid)) {
        if (error != nullptr) *error = QStringLiteral("尚未登录，无法读取用户资料");
        return false;
    }

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", QStringLiteral("/api/users/%1").arg(uid), QByteArray(), &status, &body,
                 &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }

    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("读取用户资料失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;

    const QJsonObject user = QJsonDocument::fromJson(body).object().value("user").toObject();
    out->uid = user.value("uid").toInt(-1);
    out->name = user.value("name").toString();
    out->role = user.value("role").toString(QStringLiteral("user"));
    out->status = user.value("status").toString(QStringLiteral("active"));
    out->banReason = user.value("banReason").toString();
    out->banUntil = static_cast<qint64>(user.value("banUntil").toDouble());
    out->createdAt = static_cast<qint64>(user.value("createdAt").toDouble());
    out->lastLoginAt = static_cast<qint64>(user.value("lastLoginAt").toDouble());
    out->interests.clear();
    for (const QJsonValue& tag : user.value("interests").toArray()) out->interests.append(tag.toString());
    out->favorites.clear();
    for (const QJsonValue& v : user.value("favorites").toArray()) out->favorites.append(v.toInt());
    out->history.clear();
    for (const QJsonValue& v : user.value("history").toArray()) out->history.append(v.toInt());
    return true;
}

// ---------------------------------------------------------------------------
// 用户数据（需要 token）
// ---------------------------------------------------------------------------
namespace {

QByteArray patchJson(const QJsonObject& obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

}  // namespace

bool RemoteStore::pushInterests(int uid, const QStringList& tags, QString* error) {
    QJsonObject payload;
    QJsonArray array;
    for (const QString& tag : tags) array.append(tag);
    payload.insert("tags", array);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/interests").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("保存兴趣失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::pushFavorite(int uid, int poiUid, bool on, QString* error) {
    QJsonObject payload;
    payload.insert("poiUid", poiUid);
    payload.insert("on", on);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/favorites").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("同步收藏失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::pushVisit(int uid, int poiUid, QString* error) {
    QJsonObject payload;
    payload.insert("poiUid", poiUid);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/history").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("同步足迹失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::changePassword(int uid, const QString& oldPassword, const QString& newPassword,
                                 QString* error) {
    QJsonObject payload;
    payload.insert("oldPassword", oldPassword);
    payload.insert("newPassword", newPassword);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/password").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("修改口令失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::resetPassword(int uid, const QString& newPassword, QString* error) {
    QJsonObject payload;
    payload.insert("newPassword", newPassword);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/reset-password").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("重置口令失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::setRole(int uid, const QString& role, QString* error) {
    QJsonObject payload;
    payload.insert("role", role);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/role").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("调整角色失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::deleteUser(int uid, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("DELETE", QStringLiteral("/api/users/%1").arg(uid), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = QJsonDocument::fromJson(body).object().value("error").toString(
                QStringLiteral("删除账号失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// 日记
// ---------------------------------------------------------------------------
bool RemoteStore::fetchDiaries(std::vector<travel::DiaryEntry>* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    // 带上令牌：服务端据此给每条评论附 myReaction（我投过赞还是踩）。
    // 不带的话游客视角全是 0，界面就永远画不出选中态。
    // request() 内部只在真的有 token 时才加 Authorization 头，未登录也安全。
    if (!request("GET", "/api/diaries", QByteArray(), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("拉取日记失败（HTTP %1）").arg(status);
        return false;
    }
    if (out == nullptr) return true;

    out->clear();
    const QJsonArray diaries = QJsonDocument::fromJson(body).object().value("diaries").toArray();
    for (const QJsonValue& value : diaries) {
        const QJsonObject obj = value.toObject();
        travel::DiaryEntry entry;
        entry.id = obj.value("id").toInt();
        entry.title = obj.value("title").toString().toStdString();
        entry.authorId = obj.value("authorId").toString().toStdString();
        entry.authorUid = obj.value("authorUid").toInt(0);
        entry.authorName = obj.value("authorName").toString().toStdString();
        entry.destination = obj.value("destination").toString().toStdString();
        entry.sourceInfo = obj.value("sourceInfo").toString().toStdString();
        entry.ipLocation = obj.value("ipLocation").toString().toStdString();
        entry.content = obj.value("content").toString().toStdString();
        entry.tags.clear();
        for (const QJsonValue& tag : obj.value("tags").toArray()) entry.tags.push_back(tag.toString().toStdString());
        entry.imagePaths.clear();
        for (const QJsonValue& p : obj.value("imagePaths").toArray()) entry.imagePaths.push_back(p.toString().toStdString());
        entry.videoPaths.clear();
        for (const QJsonValue& p : obj.value("videoPaths").toArray()) entry.videoPaths.push_back(p.toString().toStdString());
        entry.comments.clear();
        for (const QJsonValue& c : obj.value("comments").toArray()) {
            const QJsonObject item = c.toObject();
            travel::DiaryComment comment;
            comment.id = item.value("id").toInt();
            comment.parentId = item.value("parentId").toInt();
            comment.author = item.value("author").toString().toStdString();
            comment.authorUid = item.value("authorUid").toInt(0);
            comment.rating = item.value("rating").toDouble(0.0);
            comment.content = item.value("content").toString().toStdString();
            comment.source = item.value("source").toString().toStdString();
            comment.date = item.value("date").toString().toStdString();
            comment.ipLocation = item.value("ipLocation").toString().toStdString();
            comment.likes = item.value("likes").toInt();
            comment.dislikes = item.value("dislikes").toInt();
            // 「我投过什么票」只有带令牌读取时服务端才算得出来，游客拿到的是 0。
            // 本地用投票名单表达同一件事，这里把服务端的结论还原成名单，
            // 让离线与服务端两条路的界面逻辑完全一致。
            const int mine = item.value("myReaction").toInt();
            const std::string viewer = viewerName_.toStdString();
            if (!viewer.empty() && mine == 1) comment.likedBy.push_back(viewer);
            if (!viewer.empty() && mine == -1) comment.dislikedBy.push_back(viewer);
            entry.comments.push_back(comment);
        }
        entry.views = obj.value("views").toInt();
        entry.ratingSum = obj.value("ratingSum").toDouble();
        entry.ratingCount = obj.value("ratingCount").toInt();
        entry.createdAt = static_cast<int64_t>(obj.value("createdAt").toDouble());
        entry.compressionAlgo = static_cast<travel::CompressionAlgo>(obj.value("compressionAlgo").toInt());
        entry.originalContentBytes = static_cast<size_t>(obj.value("originalContentBytes").toDouble());
        entry.compressedContentBytes = static_cast<size_t>(obj.value("compressedContentBytes").toDouble());
        out->push_back(std::move(entry));
    }
    return true;
}

bool RemoteStore::pushDiary(const travel::DiaryEntry& entry, int* outId, QString* error,
                            bool* outFiltered) {
    QJsonObject payload;
    payload.insert("id", entry.id);
    payload.insert("title", QString::fromStdString(entry.title));
    payload.insert("authorId", QString::fromStdString(entry.authorId));
    payload.insert("authorName", QString::fromStdString(entry.authorName));
    payload.insert("destination", QString::fromStdString(entry.destination));
    payload.insert("sourceInfo", QString::fromStdString(entry.sourceInfo));
    if (!entry.ipLocation.empty()) {
        payload.insert("ipLocation", QString::fromStdString(entry.ipLocation));
    }
    payload.insert("content", QString::fromStdString(entry.content));
    QJsonArray tags;
    for (const std::string& tag : entry.tags) tags.append(QString::fromStdString(tag));
    payload.insert("tags", tags);
    QJsonArray images;
    for (const std::string& p : entry.imagePaths) images.append(QString::fromStdString(p));
    payload.insert("imagePaths", images);
    QJsonArray videos;
    for (const std::string& p : entry.videoPaths) videos.append(QString::fromStdString(p));
    payload.insert("videoPaths", videos);
    QJsonArray comments;
    for (const travel::DiaryComment& comment : entry.comments) {
        QJsonObject item;
        // 带上客户端 id 与 parentId：服务端整体覆盖评论时靠前者重建「旧 id → 新 id」映射，
        // 再据此回填回复关系；不带的话所有回复都会掉成顶层。
        item.insert("id", comment.id);
        item.insert("parentId", comment.parentId);
        item.insert("author", QString::fromStdString(comment.author));
        item.insert("rating", comment.rating);
        item.insert("content", QString::fromStdString(comment.content));
        item.insert("source", QString::fromStdString(comment.source));
        item.insert("date", QString::fromStdString(comment.date));
        comments.append(item);
    }
    payload.insert("comments", comments);
    payload.insert("views", entry.views);
    payload.insert("ratingSum", entry.ratingSum);
    payload.insert("ratingCount", entry.ratingCount);
    payload.insert("createdAt", static_cast<double>(entry.createdAt));
    payload.insert("compressionAlgo", static_cast<int>(entry.compressionAlgo));
    payload.insert("originalContentBytes", static_cast<double>(entry.originalContentBytes));
    payload.insert("compressedContentBytes", static_cast<double>(entry.compressedContentBytes));

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/diaries", patchJson(payload), &status, &body, &err, -1,
                 sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("保存日记失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (outId != nullptr) *outId = obj.value("id").toInt(entry.id);
    if (outFiltered != nullptr) *outFiltered = obj.value("filtered").toBool(false);
    return true;
}

bool RemoteStore::deleteDiary(int diaryId, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("DELETE", QStringLiteral("/api/diaries/%1").arg(diaryId), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("删除日记失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::bumpViews(int diaryId, int* views, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/diaries/%1/view").arg(diaryId), QByteArray("{}"),
                 &status, &body, &err)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("更新浏览量失败（HTTP %1）").arg(status);
        return false;
    }
    if (views != nullptr) *views = QJsonDocument::fromJson(body).object().value("views").toInt();
    return true;
}

bool RemoteStore::rateDiary(int diaryId, double score, QString* error) {
    QJsonObject payload;
    payload.insert("score", score);
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/diaries/%1/rate").arg(diaryId), patchJson(payload),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("评分失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::addComment(int diaryId, const travel::DiaryComment& comment, QString* error,
                             QString* outContent, int* outCommentId, bool* outFiltered,
                             QString* outIpLocation) {
    QJsonObject payload;
    payload.insert("author", QString::fromStdString(comment.author));
    payload.insert("rating", comment.rating);
    payload.insert("content", QString::fromStdString(comment.content));
    payload.insert("source", QString::fromStdString(comment.source));
    payload.insert("date", QString::fromStdString(comment.date));
    // 0 表示顶层点评；非 0 是回复的父评论 id（服务端会校验父评论属于同一篇日记）
    payload.insert("parentId", comment.parentId);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/diaries/%1/comments").arg(diaryId), patchJson(payload),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("发表评论失败（HTTP %1）").arg(status));
        }
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (outCommentId != nullptr) *outCommentId = obj.value("id").toInt(0);
    if (outContent != nullptr) {
        const QString returned = obj.value("content").toString();
        *outContent = returned.isEmpty() ? QString::fromStdString(comment.content) : returned;
    }
    if (outFiltered != nullptr) *outFiltered = obj.value("filtered").toBool(false);
    if (outIpLocation != nullptr) *outIpLocation = obj.value("ipLocation").toString();
    return true;
}

bool RemoteStore::uploadAvatar(int uid, const QByteArray& pngBytes, QString* error) {
    QJsonObject payload;
    payload.insert("pngBase64", QString::fromLatin1(pngBytes.toBase64()));
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/avatar").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("上传头像失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::deleteAvatar(int uid, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("DELETE", QStringLiteral("/api/users/%1/avatar").arg(uid), QByteArray(),
                 &status, &body, &err, -1, uid)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("清除远端头像失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::reactComment(int diaryId, int commentId, int kind, int* outLikes,
                               int* outDislikes, int* outMyReaction, QString* error) {
    // 「取消」用一个显式的 none 表示：服务端照 kind 与已有记录比对来定目标状态，
    // 客户端不需要先知道自己当前投的是赞还是踩，避免两次请求之间状态被别处改掉。
    QString kindText = QStringLiteral("none");
    if (kind == 1) {
        kindText = QStringLiteral("like");
    } else if (kind == -1) {
        kindText = QStringLiteral("dislike");
    }
    QJsonObject payload;
    payload.insert("kind", kindText);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST",
                 QStringLiteral("/api/diaries/%1/comments/%2/react").arg(diaryId).arg(commentId),
                 patchJson(payload), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            if (status == 401) {
                *error = QStringLiteral("点赞需要先登录服务器账号");
            } else if (status == 404) {
                // 404 有两种来源，必须把服务端原话透出来才分得清：
                //   旧版 server.py 根本没有这个路由 → "未知接口：POST /api/diaries/..."；
                //   新版但评论 id 对不上           → "评论不存在"。
                // 自己编一句「可能是版本问题」只会把排查方向带偏。
                const QString serverMsg =
                    QJsonDocument::fromJson(body).object().value("error").toString();
                *error = serverMsg.isEmpty()
                             ? QStringLiteral("服务器上没有这条评论（HTTP 404）")
                             : QStringLiteral("服务器拒绝：%1").arg(serverMsg);
            } else {
                *error = QStringLiteral("点赞失败（HTTP %1）").arg(status);
            }
        }
        return false;
    }
    // 服务端回最新计数，界面直接用它，不再自己猜加减一
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (outLikes != nullptr) *outLikes = obj.value("likes").toInt();
    if (outDislikes != nullptr) *outDislikes = obj.value("dislikes").toInt();
    if (outMyReaction != nullptr) *outMyReaction = obj.value("myReaction").toInt();
    return true;
}

// ---------------------------------------------------------------------------
// 统计与迁移
// ---------------------------------------------------------------------------
bool RemoteStore::stats(int* userCount, int* diaryCount, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/health", QByteArray(), &status, &body, &err, 3000)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("读取统计失败（HTTP %1）").arg(status);
        return false;
    }
    const QJsonObject statsObj = QJsonDocument::fromJson(body).object().value("stats").toObject();
    if (userCount != nullptr) *userCount = statsObj.value("users").toInt();
    if (diaryCount != nullptr) *diaryCount = statsObj.value("diaries").toInt();
    return true;
}

bool RemoteStore::importUsers(const QVector<QJsonObject>* users, int* imported, QString* error) {
    QJsonArray array;
    if (users != nullptr) {
        for (const QJsonObject& item : *users) array.append(item);
    }
    QJsonObject payload;
    payload.insert("users", array);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/users/import", patchJson(payload), &status, &body, &err, 20000)) {
        if (error != nullptr) *error = err;
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (status != 200) {
        if (error != nullptr) *error = obj.value("error").toString(QStringLiteral("导入用户失败"));
        return false;
    }
    if (imported != nullptr) *imported = obj.value("imported").toInt();
    return true;
}

bool RemoteStore::importDiaries(const std::vector<travel::DiaryEntry>& entries, int* imported,
                                QString* error) {
    QJsonArray array;
    for (const travel::DiaryEntry& entry : entries) {
        QJsonObject payload;
        payload.insert("id", entry.id);
        payload.insert("title", QString::fromStdString(entry.title));
        payload.insert("authorId", QString::fromStdString(entry.authorId));
        payload.insert("authorName", QString::fromStdString(entry.authorName));
        payload.insert("destination", QString::fromStdString(entry.destination));
        payload.insert("sourceInfo", QString::fromStdString(entry.sourceInfo));
        payload.insert("content", QString::fromStdString(entry.content));
        QJsonArray tags;
        for (const std::string& tag : entry.tags) tags.append(QString::fromStdString(tag));
        payload.insert("tags", tags);
        QJsonArray images;
        for (const std::string& p : entry.imagePaths) images.append(QString::fromStdString(p));
        payload.insert("imagePaths", images);
        QJsonArray videos;
        for (const std::string& p : entry.videoPaths) videos.append(QString::fromStdString(p));
        payload.insert("videoPaths", videos);
        QJsonArray comments;
        for (const travel::DiaryComment& comment : entry.comments) {
            QJsonObject item;
            item.insert("author", QString::fromStdString(comment.author));
            item.insert("rating", comment.rating);
            item.insert("content", QString::fromStdString(comment.content));
            item.insert("source", QString::fromStdString(comment.source));
            item.insert("date", QString::fromStdString(comment.date));
            comments.append(item);
        }
        payload.insert("comments", comments);
        payload.insert("views", entry.views);
        payload.insert("ratingSum", entry.ratingSum);
        payload.insert("ratingCount", entry.ratingCount);
        payload.insert("createdAt", static_cast<double>(entry.createdAt));
        payload.insert("compressionAlgo", static_cast<int>(entry.compressionAlgo));
        payload.insert("originalContentBytes", static_cast<double>(entry.originalContentBytes));
        payload.insert("compressedContentBytes", static_cast<double>(entry.compressedContentBytes));
        array.append(payload);
    }
    QJsonObject root;
    root.insert("diaries", array);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/diaries/import", patchJson(root), &status, &body, &err, 30000)) {
        if (error != nullptr) *error = err;
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (status != 200) {
        if (error != nullptr) *error = obj.value("error").toString(QStringLiteral("导入日记失败"));
        return false;
    }
    if (imported != nullptr) *imported = obj.value("imported").toInt();
    return true;
}

// ---------------------------------------------------------------------------
// 管理员后台接口（/api/admin/*）
// ---------------------------------------------------------------------------
bool RemoteStore::adminLogin(const QString& name, const QString& password, int* uid,
                             QString* error) {
    QJsonObject payload;
    payload.insert("name", name);
    payload.insert("password", password);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/admin/login", patchJson(payload), &status, &body, &err)) {
        if (error != nullptr) *error = err;
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("管理员登录失败（HTTP %1）").arg(status));
        }
        return false;
    }
    const int gotUid = obj.value("uid").toInt(-1);
    if (uid != nullptr) *uid = gotUid;
    const QString token = obj.value("token").toString();
    if (!token.isEmpty() && gotUid > 0) {
        tokens_.insert(gotUid, token);
        sessionUid_ = gotUid;
    }
    return true;
}

bool RemoteStore::adminDashboard(AdminDashboardSummary* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/admin/dashboard", QByteArray(), &status, &body, &err, -1,
                 sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取运营概览失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    const QJsonObject s = QJsonDocument::fromJson(body).object().value("summary").toObject();
    out->totalUsers = s.value("totalUsers").toInt();
    out->activeUsers = s.value("activeUsers").toInt();
    out->adminUsers = s.value("adminUsers").toInt();
    out->bannedUsers = s.value("bannedUsers").toInt();
    out->mutedUsers = s.value("mutedUsers").toInt();
    out->totalDiaries = s.value("totalDiaries").toInt();
    out->totalComments = s.value("totalComments").toInt();
    out->hiddenComments = s.value("hiddenComments").toInt();
    out->bannedWordsCount = s.value("bannedWordsCount").toInt();
    out->bannedWordHits = s.value("bannedWordHits").toInt();
    return true;
}

bool RemoteStore::adminListUsers(QVector<RemoteUserSummary>* out, const QString& query,
                                 const QString& statusFilter, const QString& roleFilter,
                                 QString* error) {
    QUrlQuery q;
    if (!query.trimmed().isEmpty()) q.addQueryItem(QStringLiteral("q"), query.trimmed());
    if (!statusFilter.isEmpty() && statusFilter != QLatin1String("all")) {
        q.addQueryItem(QStringLiteral("status"), statusFilter);
    }
    if (!roleFilter.isEmpty() && roleFilter != QLatin1String("all")) {
        q.addQueryItem(QStringLiteral("role"), roleFilter);
    }
    QString path = QStringLiteral("/api/admin/users");
    const QString encoded = q.toString(QUrl::FullyEncoded);
    if (!encoded.isEmpty()) path += QLatin1Char('?') + encoded;

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", path, QByteArray(), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取用户列表失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray users = QJsonDocument::fromJson(body).object().value("users").toArray();
    for (const QJsonValue& value : users) {
        const QJsonObject item = value.toObject();
        RemoteUserSummary u;
        u.uid = item.value("uid").toInt(-1);
        u.name = item.value("name").toString();
        u.role = item.value("role").toString(QStringLiteral("user"));
        u.status = item.value("status").toString(QStringLiteral("active"));
        u.banReason = item.value("banReason").toString();
        u.banUntil = static_cast<qint64>(item.value("banUntil").toDouble());
        u.createdAt = static_cast<qint64>(item.value("createdAt").toDouble());
        u.lastLoginAt = static_cast<qint64>(item.value("lastLoginAt").toDouble());
        for (const QJsonValue& tag : item.value("interests").toArray()) {
            u.interests.append(tag.toString());
        }
        u.favoriteCount = item.value("favoriteCount").toInt();
        u.historyCount = item.value("historyCount").toInt();
        u.diaryCount = item.value("diaryCount").toInt();
        u.commentCount = item.value("commentCount").toInt();
        out->append(u);
    }
    return true;
}

bool RemoteStore::adminFetchUserDetail(int uid, AdminUserDetail* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", QStringLiteral("/api/admin/users/%1").arg(uid), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取用户档案失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    const QJsonObject u = QJsonDocument::fromJson(body).object().value("user").toObject();
    out->profile = RemoteUserInfo{};
    out->profile.uid = u.value("uid").toInt(-1);
    out->profile.name = u.value("name").toString();
    out->profile.role = u.value("role").toString(QStringLiteral("user"));
    out->profile.status = u.value("status").toString(QStringLiteral("active"));
    out->profile.banReason = u.value("banReason").toString();
    out->profile.banUntil = static_cast<qint64>(u.value("banUntil").toDouble());
    out->profile.createdAt = static_cast<qint64>(u.value("createdAt").toDouble());
    out->profile.lastLoginAt = static_cast<qint64>(u.value("lastLoginAt").toDouble());
    for (const QJsonValue& v : u.value("interests").toArray()) out->profile.interests.append(v.toString());
    for (const QJsonValue& v : u.value("favorites").toArray()) out->profile.favorites.append(v.toInt());
    for (const QJsonValue& v : u.value("history").toArray()) out->profile.history.append(v.toInt());

    out->diaries.clear();
    for (const QJsonValue& v : u.value("diaries").toArray()) {
        const QJsonObject d = v.toObject();
        AdminUserDiaryItem item;
        item.id = d.value("id").toInt();
        item.title = d.value("title").toString();
        item.destination = d.value("destination").toString();
        item.views = d.value("views").toInt();
        item.avgRating = d.value("avgRating").toDouble();
        item.createdAt = static_cast<qint64>(d.value("createdAt").toDouble());
        out->diaries.append(item);
    }

    out->comments.clear();
    for (const QJsonValue& v : u.value("comments").toArray()) {
        const QJsonObject c = v.toObject();
        AdminUserCommentItem item;
        item.id = c.value("id").toInt();
        item.diaryId = c.value("diaryId").toInt();
        item.diaryTitle = c.value("diaryTitle").toString();
        item.content = c.value("content").toString();
        item.rating = c.value("rating").toDouble();
        item.date = c.value("date").toString();
        item.createdAt = static_cast<qint64>(c.value("createdAt").toDouble());
        item.status = c.value("status").toString(QStringLiteral("normal"));
        item.moderationReason = c.value("moderationReason").toString();
        item.parentId = c.value("parentId").toInt();
        out->comments.append(item);
    }
    return true;
}

bool RemoteStore::adminBanUser(int uid, const QString& statusTarget, const QString& reason,
                               double durationHours, QString* error) {
    QJsonObject payload;
    payload.insert("status", statusTarget);
    payload.insert("reason", reason);
    payload.insert("durationHours", durationHours);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/admin/users/%1/ban").arg(uid), patchJson(payload),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("更新封禁状态失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::adminListComments(QVector<AdminCommentItem>* out, const QString& query,
                                    const QString& statusFilter, int diaryId, QString* error) {
    QUrlQuery q;
    if (!query.trimmed().isEmpty()) q.addQueryItem(QStringLiteral("q"), query.trimmed());
    if (!statusFilter.isEmpty() && statusFilter != QLatin1String("all")) {
        q.addQueryItem(QStringLiteral("status"), statusFilter);
    }
    if (diaryId > 0) q.addQueryItem(QStringLiteral("diaryId"), QString::number(diaryId));
    QString path = QStringLiteral("/api/admin/comments");
    const QString encoded = q.toString(QUrl::FullyEncoded);
    if (!encoded.isEmpty()) path += QLatin1Char('?') + encoded;

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", path, QByteArray(), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取评论列表失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("comments").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject c = value.toObject();
        AdminCommentItem item;
        item.id = c.value("id").toInt();
        item.diaryId = c.value("diaryId").toInt();
        item.diaryTitle = c.value("diaryTitle").toString();
        item.destination = c.value("destination").toString();
        item.parentId = c.value("parentId").toInt();
        item.author = c.value("author").toString();
        item.authorUid = c.value("authorUid").toInt();
        item.authorStatus = c.value("authorStatus").toString(QStringLiteral("active"));
        item.rating = c.value("rating").toDouble();
        item.content = c.value("content").toString();
        item.source = c.value("source").toString();
        item.date = c.value("date").toString();
        item.createdAt = static_cast<qint64>(c.value("createdAt").toDouble());
        item.status = c.value("status").toString(QStringLiteral("normal"));
        item.moderationReason = c.value("moderationReason").toString();
        item.moderatedBy = c.value("moderatedBy").toString();
        item.moderatedAt = static_cast<qint64>(c.value("moderatedAt").toDouble());
        item.likes = c.value("likes").toInt();
        item.dislikes = c.value("dislikes").toInt();
        for (const QJsonValue& w : c.value("matchedBannedWords").toArray()) {
            item.matchedBannedWords.append(w.toString());
        }
        out->append(item);
    }
    return true;
}

bool RemoteStore::adminListDiaries(QVector<AdminDiaryItem>* out, const QString& query,
                                   QString* error) {
    QUrlQuery q;
    if (!query.trimmed().isEmpty()) q.addQueryItem(QStringLiteral("q"), query.trimmed());
    QString path = QStringLiteral("/api/admin/diaries");
    const QString encoded = q.toString(QUrl::FullyEncoded);
    if (!encoded.isEmpty()) path += QLatin1Char('?') + encoded;

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", path, QByteArray(), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取游记列表失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("diaries").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject d = value.toObject();
        AdminDiaryItem item;
        item.id = d.value("id").toInt();
        item.title = d.value("title").toString();
        item.authorName = d.value("authorName").toString();
        item.destination = d.value("destination").toString();
        item.views = d.value("views").toInt();
        item.avgRating = d.value("avgRating").toDouble();
        item.ratingCount = d.value("ratingCount").toInt();
        item.commentCount = d.value("commentCount").toInt();
        item.hiddenCommentCount = d.value("hiddenCommentCount").toInt();
        item.createdAt = static_cast<qint64>(d.value("createdAt").toDouble());
        item.contentPreview = d.value("contentPreview").toString();
        out->append(item);
    }
    return true;
}

bool RemoteStore::adminDeleteDiary(int diaryId, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("DELETE", QStringLiteral("/api/admin/diaries/%1").arg(diaryId), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("删除游记失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::adminSetCommentStatus(int commentId, const QString& targetStatus,
                                        const QString& reason, QString* error) {
    QJsonObject payload;
    payload.insert("status", targetStatus);
    payload.insert("reason", reason);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/admin/comments/%1/status").arg(commentId),
                 patchJson(payload), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("更新评论状态失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::adminDeleteComment(int commentId, int* outDeletedCount, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("DELETE", QStringLiteral("/api/admin/comments/%1").arg(commentId), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("删除评论失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (outDeletedCount != nullptr) {
        *outDeletedCount = QJsonDocument::fromJson(body).object().value("deletedCount").toInt(1);
    }
    return true;
}

bool RemoteStore::adminScanComments(const QString& action, AdminScanResult* out, QString* error) {
    QJsonObject payload;
    payload.insert("action", action);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/admin/comments/scan", patchJson(payload), &status, &body, &err,
                 15000, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("全站评论扫描失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out != nullptr) {
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        out->scanned = obj.value("scanned").toInt();
        out->matchedCount = obj.value("matchedCount").toInt();
        out->affectedCount = obj.value("affectedCount").toInt();
    }
    return true;
}

bool RemoteStore::adminListBannedWords(QVector<AdminBannedWord>* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/admin/banned-words", QByteArray(), &status, &body, &err, -1,
                 sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取违禁词库失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("words").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject w = value.toObject();
        AdminBannedWord item;
        item.id = w.value("id").toInt();
        item.word = w.value("word").toString();
        item.mode = w.value("mode").toString(QStringLiteral("block"));
        item.category = w.value("category").toString(QStringLiteral("自定义"));
        item.hitCount = w.value("hitCount").toInt();
        item.createdBy = w.value("createdBy").toString();
        item.createdAt = static_cast<qint64>(w.value("createdAt").toDouble());
        out->append(item);
    }
    return true;
}

bool RemoteStore::adminAddBannedWords(const QStringList& words, const QString& mode,
                                      const QString& category, int* outAdded, QString* error) {
    QJsonArray arr;
    for (const QString& w : words) {
        if (!w.trimmed().isEmpty()) arr.append(w.trimmed());
    }
    QJsonObject payload;
    payload.insert("words", arr);
    payload.insert("mode", mode);
    payload.insert("category", category);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/admin/banned-words", patchJson(payload), &status, &body, &err, -1,
                 sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("添加违禁词失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (outAdded != nullptr) {
        *outAdded = QJsonDocument::fromJson(body).object().value("added").toInt();
    }
    return true;
}

bool RemoteStore::adminUpdateBannedWord(int wordId, const QString& mode, const QString& category,
                                        QString* error) {
    QJsonObject payload;
    if (!mode.isEmpty()) payload.insert("mode", mode);
    if (!category.isEmpty()) payload.insert("category", category);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("PUT", QStringLiteral("/api/admin/banned-words/%1").arg(wordId),
                 patchJson(payload), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("更新违禁词失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::adminDeleteBannedWord(int wordId, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("DELETE", QStringLiteral("/api/admin/banned-words/%1").arg(wordId), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("删除违禁词失败（HTTP %1）").arg(status));
        }
        return false;
    }
    return true;
}

bool RemoteStore::adminTestBannedWords(const QString& text, AdminModerateTestResult* out,
                                       QString* error) {
    QJsonObject payload;
    payload.insert("text", text);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/admin/banned-words/test", patchJson(payload), &status, &body, &err,
                 -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("检测文本失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out != nullptr) {
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        out->blocked = obj.value("blocked").toBool(false);
        out->filtered = obj.value("filtered").toBool(false);
        out->filteredText = obj.value("filteredText").toString();
        out->blockedWords.clear();
        for (const QJsonValue& v : obj.value("blockedWords").toArray()) {
            out->blockedWords.append(v.toString());
        }
        out->maskedWords.clear();
        for (const QJsonValue& v : obj.value("maskedWords").toArray()) {
            out->maskedWords.append(v.toString());
        }
    }
    return true;
}

bool RemoteStore::adminListLogs(QVector<AdminAuditLogItem>* out, int limit, const QString& action,
                                QString* error) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("limit"), QString::number(qBound(1, limit, 500)));
    if (!action.trimmed().isEmpty()) q.addQueryItem(QStringLiteral("action"), action.trimmed());
    const QString path = QStringLiteral("/api/admin/logs?") + q.toString(QUrl::FullyEncoded);

    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", path, QByteArray(), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取审计日志失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("logs").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject item = value.toObject();
        AdminAuditLogItem log;
        log.id = item.value("id").toInt();
        log.adminUid = item.value("adminUid").toInt();
        log.adminName = item.value("adminName").toString();
        log.action = item.value("action").toString();
        log.targetType = item.value("targetType").toString();
        log.targetId = item.value("targetId").toString();
        log.detail = item.value("detail").toString();
        log.createdAt = static_cast<qint64>(item.value("createdAt").toDouble());
        out->append(log);
    }
    return true;
}

// ---------------------------------------------------------------------------
// 实时同步与旅友互通平台接口
// ---------------------------------------------------------------------------
bool RemoteStore::fetchSyncVersion(SyncVersionInfo* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/sync/version", QByteArray(), &status, &body, &err, 2500)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("同步版本号读取失败（HTTP %1）").arg(status);
        return false;
    }
    if (out != nullptr) {
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        out->usersRev = static_cast<qint64>(obj.value("usersRev").toDouble());
        out->diariesRev = static_cast<qint64>(obj.value("diariesRev").toDouble());
        out->commentsRev = static_cast<qint64>(obj.value("commentsRev").toDouble());
        out->bannedWordsRev = static_cast<qint64>(obj.value("bannedWordsRev").toDouble());
        out->messagesRev = static_cast<qint64>(obj.value("messagesRev").toDouble());
        out->serverTime = static_cast<qint64>(obj.value("serverTime").toDouble());
    }
    return true;
}

bool RemoteStore::fetchServerInfo(ServerInfo* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/server-info", QByteArray(), &status, &body, &err, 3000)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) *error = QStringLiteral("读取平台接入信息失败（HTTP %1）").arg(status);
        return false;
    }
    if (out != nullptr) {
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        out->version = obj.value("version").toString();
        out->port = obj.value("port").toInt(8710);
        out->localUrl = obj.value("localUrl").toString();
        out->lanUrls.clear();
        for (const QJsonValue& v : obj.value("lanUrls").toArray()) {
            out->lanUrls.append(v.toString());
        }
    }
    return true;
}

bool RemoteStore::fetchCommunityUsers(QVector<CommunityUserItem>* out, const QString& query,
                                      QString* error) {
    QString path = QStringLiteral("/api/community/users");
    if (!query.trimmed().isEmpty()) {
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), query.trimmed());
        path += QLatin1Char('?') + q.toString(QUrl::FullyEncoded);
    }
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", path, QByteArray(), &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("加载旅友名录失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("users").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject u = value.toObject();
        CommunityUserItem item;
        item.uid = u.value("uid").toInt();
        item.name = u.value("name").toString();
        item.role = u.value("role").toString(QStringLiteral("user"));
        item.status = u.value("status").toString(QStringLiteral("active"));
        for (const QJsonValue& t : u.value("interests").toArray()) item.interests.append(t.toString());
        item.followerCount = u.value("followerCount").toInt();
        item.followingCount = u.value("followingCount").toInt();
        item.diaryCount = u.value("diaryCount").toInt();
        item.commentCount = u.value("commentCount").toInt();
        item.favoriteCount = u.value("favoriteCount").toInt();
        item.isFollowing = u.value("isFollowing").toBool(false);
        item.isMe = u.value("isMe").toBool(false);
        item.lastLoginAt = static_cast<qint64>(u.value("lastLoginAt").toDouble());
        out->append(item);
    }
    return true;
}

bool RemoteStore::fetchCommunityUserProfile(int uid, CommunityUserProfile* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", QStringLiteral("/api/community/users/%1").arg(uid), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取旅友主页失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    const QJsonObject u = QJsonDocument::fromJson(body).object().value("user").toObject();
    *out = CommunityUserProfile{};
    out->uid = u.value("uid").toInt();
    out->name = u.value("name").toString();
    out->role = u.value("role").toString(QStringLiteral("user"));
    out->status = u.value("status").toString(QStringLiteral("active"));
    for (const QJsonValue& t : u.value("interests").toArray()) out->interests.append(t.toString());
    out->followerCount = u.value("followerCount").toInt();
    out->followingCount = u.value("followingCount").toInt();
    out->isFollowing = u.value("isFollowing").toBool(false);
    for (const QJsonValue& v : u.value("diaries").toArray()) {
        const QJsonObject d = v.toObject();
        AdminUserDiaryItem item;
        item.id = d.value("id").toInt();
        item.title = d.value("title").toString();
        item.destination = d.value("destination").toString();
        item.views = d.value("views").toInt();
        item.avgRating = d.value("avgRating").toDouble();
        item.createdAt = static_cast<qint64>(d.value("createdAt").toDouble());
        out->diaries.append(item);
    }
    for (const QJsonValue& v : u.value("comments").toArray()) {
        const QJsonObject c = v.toObject();
        AdminUserCommentItem item;
        item.id = c.value("id").toInt();
        item.diaryId = c.value("diaryId").toInt();
        item.diaryTitle = c.value("diaryTitle").toString();
        item.content = c.value("content").toString();
        item.rating = c.value("rating").toDouble();
        item.date = c.value("date").toString();
        item.status = c.value("hidden").toBool(false) ? QStringLiteral("hidden") : QStringLiteral("normal");
        out->comments.append(item);
    }
    return true;
}

bool RemoteStore::setFollowUser(int targetUid, bool follow, int* outFollowerCount, QString* error) {
    QJsonObject payload;
    payload.insert("follow", follow);
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", QStringLiteral("/api/users/%1/follow").arg(targetUid), patchJson(payload),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("关注操作失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (outFollowerCount != nullptr) {
        *outFollowerCount = QJsonDocument::fromJson(body).object().value("followerCount").toInt();
    }
    return true;
}

bool RemoteStore::fetchConversations(QVector<ConversationItem>* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", "/api/messages/conversations", QByteArray(), &status, &body, &err, -1,
                 sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("加载私信会话失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("conversations").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject c = value.toObject();
        ConversationItem item;
        item.peerUid = c.value("peerUid").toInt();
        item.peerName = c.value("peerName").toString();
        item.peerRole = c.value("peerRole").toString();
        item.peerStatus = c.value("peerStatus").toString();
        item.lastMessage = c.value("lastMessage").toString();
        item.lastTime = static_cast<qint64>(c.value("lastTime").toDouble());
        item.unreadCount = c.value("unreadCount").toInt();
        out->append(item);
    }
    return true;
}

bool RemoteStore::fetchMessages(int peerUid, QVector<DirectMessageItem>* out, QString* error) {
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("GET", QStringLiteral("/api/messages?peerUid=%1").arg(peerUid), QByteArray(),
                 &status, &body, &err, -1, sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("读取私信记录失败（HTTP %1）").arg(status));
        }
        return false;
    }
    if (out == nullptr) return true;
    out->clear();
    const QJsonArray arr = QJsonDocument::fromJson(body).object().value("messages").toArray();
    for (const QJsonValue& value : arr) {
        const QJsonObject m = value.toObject();
        DirectMessageItem item;
        item.id = m.value("id").toInt();
        item.senderUid = m.value("senderUid").toInt();
        item.senderName = m.value("senderName").toString();
        item.receiverUid = m.value("receiverUid").toInt();
        item.content = m.value("content").toString();
        item.isRead = m.value("isRead").toBool(false);
        item.isMine = m.value("isMine").toBool(false);
        item.createdAt = static_cast<qint64>(m.value("createdAt").toDouble());
        out->append(item);
    }
    return true;
}

bool RemoteStore::sendDirectMessage(int toUid, const QString& content, DirectMessageItem* out,
                                    bool* outFiltered, QString* error) {
    QJsonObject payload;
    payload.insert("toUid", toUid);
    payload.insert("content", content);
    QByteArray body;
    int status = 0;
    QString err;
    if (!request("POST", "/api/messages", patchJson(payload), &status, &body, &err, -1,
                 sessionUid_)) {
        if (error != nullptr) *error = err;
        return false;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = extractServerError(body, QStringLiteral("发送私信失败（HTTP %1）").arg(status));
        }
        return false;
    }
    const QJsonObject m = QJsonDocument::fromJson(body).object().value("message").toObject();
    if (outFiltered != nullptr) *outFiltered = m.value("filtered").toBool(false);
    if (out != nullptr) {
        out->id = m.value("id").toInt();
        out->senderUid = m.value("senderUid").toInt();
        out->senderName = m.value("senderName").toString();
        out->receiverUid = m.value("receiverUid").toInt();
        out->content = m.value("content").toString();
        out->isMine = true;
        out->createdAt = static_cast<qint64>(m.value("createdAt").toDouble());
    }
    return true;
}

}  // namespace travel::net
