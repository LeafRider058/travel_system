// src/ui/user_session.cpp
#include "user_session.h"

#include <QDateTime>
#include <QSettings>

#include "remote_store.h"
#include "services/user_service.h"
#include "storage/user_store.h"

namespace travel::ui {

namespace {

constexpr const char* kSettingsOrg = "TravelAI";
constexpr const char* kSettingsApp = "ZhiYou";
constexpr const char* kRememberNameKey = "login/lastUserName";

QString toQt(const std::string& text) { return QString::fromStdString(text); }

// 把服务端账号档案回灌为本地快照：登录后本地也要能离线看画像 / 收藏 / 足迹，
// 推荐页的个性化排序同样依赖这份 UserService 数据。
bool pullRemoteProfile(travel::net::RemoteStore* remote,
                       ts::UserService* users,
                       int uid,
                       QString* error) {
    if (remote == nullptr || users == nullptr) {
        if (error != nullptr) *error = QStringLiteral("服务器通道未初始化");
        return false;
    }
    travel::net::RemoteUserInfo info;
    QString detailError;
    if (!remote->fetchUser(uid, &info, &detailError)) {
        if (error != nullptr) *error = detailError;
        return false;
    }
    ts::ArrayList<std::string> tags;
    for (const QString& tag : info.interests) tags.pushBack(tag.toStdString());
    ts::ArrayList<int> favorites;
    for (int poiUid : info.favorites) favorites.pushBack(poiUid);
    ts::ArrayList<int> history;
    for (int poiUid : info.history) history.pushBack(poiUid);
    users->upsertProfile(info.uid, info.name.toStdString(), tags, favorites, history,
                         info.role == QStringLiteral("admin") ? ts::UserRole::kAdmin
                                                              : ts::UserRole::kUser);
    return true;
}

}  // namespace

UserSession::UserSession(ts::UserService* users, QString usersPath, QObject* parent)
    : QObject(parent), users_(users), usersPath_(std::move(usersPath)) {}

const ts::UserRecord* UserSession::currentUser() const {
    if (users_ == nullptr || currentUid_ <= 0) return nullptr;
    return users_->findByUid(currentUid_);
}

bool UserSession::isAdmin() const {
    return users_ != nullptr && currentUid_ > 0 && users_->isAdmin(currentUid_);
}

bool UserSession::persist(QString* error) {
    if (users_ == nullptr) {
        if (error != nullptr) *error = QStringLiteral("用户服务未初始化");
        return false;
    }
    if (usersPath_.isEmpty()) {
        if (error != nullptr) *error = QStringLiteral("未找到 data/users/users.csv");
        return false;
    }
    std::string err;
    if (!ts::saveUsers(*users_, usersPath_.toStdString(), &err)) {
        if (error != nullptr) *error = toQt(err);
        return false;
    }
    return true;
}

bool UserSession::persistQuietly() {
    QString ignored;
    return persist(&ignored);
}

// ---------------------------------------------------------------------------
// 登录失败节流：同一用户名连续 5 次失败锁 30 秒（内存计数，重启即清）
// ---------------------------------------------------------------------------
int UserSession::lockSecondsLeft(const QString& name) const {
    const auto it = lockedUntil_.constFind(name.trimmed());
    if (it == lockedUntil_.constEnd()) return 0;
    const qint64 leftMs = it.value() - QDateTime::currentMSecsSinceEpoch();
    if (leftMs <= 0) return 0;
    return static_cast<int>((leftMs + 999) / 1000);
}

int UserSession::remainingAttempts(const QString& name) const {
    const int used = failures_.value(name.trimmed());
    return qMax(0, kMaxAttempts - used);
}

void UserSession::bumpFailure(const QString& name) {
    const QString key = name.trimmed();
    const int count = failures_.value(key) + 1;
    failures_.insert(key, count);
    if (count >= kMaxAttempts) {
        lockedUntil_.insert(key, QDateTime::currentMSecsSinceEpoch() + qint64(kLockSeconds) * 1000);
    }
}

void UserSession::clearFailure(const QString& name) {
    const QString key = name.trimmed();
    failures_.remove(key);
    lockedUntil_.remove(key);
}

bool UserSession::login(const QString& name, const QString& password, QString* error,
                        int* outRemaining) {
    const QString user = name.trimmed();
    const int lockLeft = lockSecondsLeft(user);
    if (lockLeft > 0) {
        if (error != nullptr) {
            *error = QStringLiteral("尝试过于频繁，请 %1 秒后再试").arg(lockLeft);
        }
        if (outRemaining != nullptr) *outRemaining = 0;
        return false;
    }

    int uid = -1;
    // 服务器优先：口令由服务端 PBKDF2 校验，成功后再把画像回灌本地做离线快照。
    // 登录只有这一份实现 —— 独立登录页 / 账号页 / 演示脚本都走这里。
    if (remoteBacked_ && remote_ != nullptr) {
        int remoteUid = -1;
        QString remoteError;
        if (!remote_->login(user, password, &remoteUid, &remoteError)) {
            bumpFailure(user);
            const int left = remainingAttempts(user);
            if (error != nullptr) {
                QString msg = remoteError;
                if (left > 0) {
                    msg += QStringLiteral("（还可尝试 %1 次）").arg(left);
                } else {
                    msg += QStringLiteral("（已锁定 %1 秒）").arg(kLockSeconds);
                }
                *error = msg;
            }
            if (outRemaining != nullptr) *outRemaining = left;
            return false;
        }
        QString pullError;
        if (!pullRemoteProfile(remote_, users_, remoteUid, &pullError)) {
            // 口令已通过，只是画像没拉下来：不改身份，避免出现"半登录"状态
            if (error != nullptr) {
                *error = QStringLiteral("登录成功，但读取画像失败：%1").arg(pullError);
            }
            if (outRemaining != nullptr) *outRemaining = kMaxAttempts;
            return false;
        }
        clearFailure(user);
        rememberUserName(user);
        setCurrentUser(remoteUid, false);
        if (outRemaining != nullptr) *outRemaining = kMaxAttempts;
        return true;
    }

    const ts::UserResult result =
        users_->login(user.toStdString(), password.toStdString(), &uid);
    if (result != ts::UserResult::Ok) {
        bumpFailure(user);
        const int left = remainingAttempts(user);
        if (error != nullptr) {
            QString msg = toQt(ts::userResultMessage(result));
            if (left > 0) {
                msg += QStringLiteral("（还可尝试 %1 次）").arg(left);
            } else {
                msg += QStringLiteral("（已锁定 %1 秒）").arg(kLockSeconds);
            }
            *error = msg;
        }
        if (outRemaining != nullptr) *outRemaining = left;
        return false;
    }

    clearFailure(user);
    rememberUserName(user);
    setCurrentUser(uid, false);
    if (outRemaining != nullptr) *outRemaining = kMaxAttempts;
    return true;
}

int UserSession::registerAndLogin(const QString& name, const QString& password, QString* error) {
    const QString user = name.trimmed();

    // 服务器优先：账号建在服务端（任何客户端都能登录），本地只留画像快照
    if (remoteBacked_ && remote_ != nullptr) {
        if (users_->findByName(user.toStdString()) != nullptr) {
            if (error != nullptr) *error = QStringLiteral("「%1」已被占用").arg(user);
            return -1;
        }
        int remoteUid = -1;
        QString remoteError;
        if (!remote_->registerUser(user, password, &remoteUid, &remoteError)) {
            if (error != nullptr) *error = remoteError;
            return -1;
        }
        QString pullError;
        if (!pullRemoteProfile(remote_, users_, remoteUid, &pullError)) {
            if (error != nullptr) {
                *error = QStringLiteral("注册成功，但读取画像失败：%1").arg(pullError);
            }
            return -1;
        }
        clearFailure(user);
        rememberUserName(user);
        setCurrentUser(remoteUid, false);
        emit usersChanged();
        return remoteUid;
    }

    int uid = -1;
    const ts::UserResult result =
        users_->registerUser(user.toStdString(), password.toStdString(), &uid);
    if (result != ts::UserResult::Ok) {
        if (error != nullptr) *error = toQt(ts::userResultMessage(result));
        return -1;
    }
    // 新账号立刻落盘：注册完直接关窗口也不该丢
    persistQuietly();
    clearFailure(user);
    rememberUserName(user);
    setCurrentUser(uid, false);
    emit usersChanged();
    return uid;
}

void UserSession::logout() {
    if (currentUid_ <= 0) return;
    setCurrentUser(-1, false);
}

void UserSession::setCurrentUser(int uid, bool persistNow) {
    const int normalized = (users_ != nullptr && uid > 0 && users_->findByUid(uid) != nullptr) ? uid : -1;
    const bool changed = normalized != currentUid_;
    currentUid_ = normalized;
    if (persistNow) persistQuietly();
    if (changed) emit currentUserChanged(currentUid_);
}

// ---------------------------------------------------------------------------
// 口令与账号管理（权限判断放在这一层，服务层只做数据）
// ---------------------------------------------------------------------------
bool UserSession::changePassword(const QString& oldPassword, const QString& newPassword,
                                 QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录");
        return false;
    }
    const ts::UserResult r =
        users_->changePassword(currentUid_, oldPassword.toStdString(), newPassword.toStdString());
    if (r != ts::UserResult::Ok) {
        if (error != nullptr) {
            *error = r == ts::UserResult::kBadCredentials ? QStringLiteral("原口令不正确")
                                                          : toQt(ts::userResultMessage(r));
        }
        return false;
    }
    persistQuietly();
    // 改密后旧口令立即失效，失败计数也该清掉
    if (const ts::UserRecord* me = currentUser()) clearFailure(toQt(me->name));
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::resetPasswordFor(int uid, const QString& newPassword, QString* error) {
    if (!isAdmin()) {
        if (error != nullptr) *error = QStringLiteral("需要管理员权限");
        return false;
    }
    const ts::UserResult r = users_->resetPassword(uid, newPassword.toStdString());
    if (r != ts::UserResult::Ok) {
        if (error != nullptr) *error = toQt(ts::userResultMessage(r));
        return false;
    }
    persistQuietly();
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::removeUser(int uid, QString* error) {
    if (!isAdmin()) {
        if (error != nullptr) *error = QStringLiteral("需要管理员权限");
        return false;
    }
    if (uid == currentUid_) {
        if (error != nullptr) *error = QStringLiteral("不能删除当前登录的账号");
        return false;
    }
    if (!users_->removeUser(uid)) {
        if (error != nullptr) *error = QStringLiteral("删除失败：账号不存在，或它是最后一个管理员");
        return false;
    }
    persistQuietly();
    emit usersChanged();
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::setRole(int uid, bool admin, QString* error) {
    if (!isAdmin()) {
        if (error != nullptr) *error = QStringLiteral("需要管理员权限");
        return false;
    }
    if (!users_->setRole(uid, admin ? ts::UserRole::kAdmin : ts::UserRole::kUser)) {
        if (error != nullptr) {
            *error = QStringLiteral("操作失败：系统至少要保留一名管理员");
        }
        return false;
    }
    persistQuietly();
    emit usersChanged();
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::setInterests(const QStringList& tags, QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录");
        return false;
    }
    ts::ArrayList<std::string> list;
    for (const QString& tag : tags) {
        const QString trimmed = tag.trimmed();
        if (!trimmed.isEmpty()) list.pushBack(trimmed.toStdString());
    }
    if (!users_->setInterests(currentUid_, list)) {
        if (error != nullptr) *error = QStringLiteral("兴趣标签保存失败");
        return false;
    }
    persistQuietly();
    emit profileChanged(currentUid_);
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::toggleFavorite(int poiUid, QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录后再收藏");
        return false;
    }
    if (users_->isFavorite(currentUid_, poiUid)) {
        users_->removeFavorite(currentUid_, poiUid);
    } else {
        users_->addFavorite(currentUid_, poiUid);
    }
    persistQuietly();
    emit profileChanged(currentUid_);
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::recordVisit(int poiUid, QString* error) {
    if (currentUid_ <= 0) return false;
    users_->recordVisit(currentUid_, poiUid);
    persistQuietly();
    emit profileChanged(currentUid_);
    if (error != nullptr) error->clear();
    return true;
}

// ---------------------------------------------------------------------------
// 记住用户名
// ---------------------------------------------------------------------------
QString UserSession::rememberedUserName() const {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    return settings.value(QString::fromUtf8(kRememberNameKey)).toString();
}

void UserSession::rememberUserName(const QString& name) {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.setValue(QString::fromUtf8(kRememberNameKey), name.trimmed());
}

void UserSession::forgetUserName() {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.remove(QString::fromUtf8(kRememberNameKey));
}

}  // namespace travel::ui
