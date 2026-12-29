// src/ui/user_session.cpp
#include "user_session.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSettings>
#include <QUuid>

#include "local_backend.h"
#include "remote_store.h"
#include "services/user_service.h"
#include "storage/user_store.h"

namespace travel::ui {

namespace {

constexpr const char* kSettingsOrg = "TravelAI";
constexpr const char* kSettingsApp = "ZhiYou";
constexpr const char* kRememberNameKey = "login/lastUserName";

// ---- 记住账号（免登录）----
constexpr const char* kAutoUidKey = "auth/rememberUid";
constexpr const char* kAutoNameKey = "auth/rememberName";
constexpr const char* kAutoTokenKey = "auth/rememberToken";
constexpr const char* kAutoRemoteKey = "auth/rememberRemote";
constexpr const char* kAutoExpireKey = "auth/rememberExpires";
constexpr const char* kMachineSecretKey = "auth/machineSecret";
constexpr const char* kAutoOptInKey = "auth/rememberOptIn";

// 本机密钥：首次使用时生成，仅存于本机 QSettings。
// 它的作用不是防御「能同时读到 QSettings 与 users.csv 的人」，而是让免登录令牌
// 无法从账号表单独伪造 —— 也保证令牌不能跨设备复制后直接使用。
QString machineSecret() {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    QString secret = settings.value(QString::fromUtf8(kMachineSecretKey)).toString();
    if (secret.isEmpty()) {
        secret = QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
        settings.setValue(QString::fromUtf8(kMachineSecretKey), secret);
        settings.sync();
    }
    return secret;
}

void clearRememberRecord() {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.remove(QString::fromUtf8(kAutoUidKey));
    settings.remove(QString::fromUtf8(kAutoNameKey));
    settings.remove(QString::fromUtf8(kAutoTokenKey));
    settings.remove(QString::fromUtf8(kAutoRemoteKey));
    settings.remove(QString::fromUtf8(kAutoExpireKey));
    settings.sync();
}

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
    if (remoteBacked_) {
        // 服务器模式下内存用户表来自远端公开画像，不含 password_hash / salt；
        // 若直接写回本地 users.csv 会清空密码摘要，破坏离线回退与单元测试。
        if (error != nullptr) error->clear();
        return true;
    }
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

bool UserSession::connectLocalBackend(QString* error) {
    return connectToServer(QStringLiteral("http://127.0.0.1:%1").arg(LocalBackend::kDefaultPort),
                           error);
}

bool UserSession::connectToServer(const QString& rawUrl, QString* error) {
    if (remote_ == nullptr) {
        if (error != nullptr) *error = QStringLiteral("服务器通道未初始化");
        return false;
    }
    QString cleanUrl = rawUrl.trimmed();
    if (cleanUrl.isEmpty()) {
        if (error != nullptr) *error = QStringLiteral("服务器地址不能为空");
        return false;
    }
    if (!cleanUrl.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) &&
        !cleanUrl.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        cleanUrl.prepend(QStringLiteral("http://"));
    }
    while (cleanUrl.endsWith(QLatin1Char('/'))) cleanUrl.chop(1);

    int localPort = LocalBackend::kDefaultPort;
    if (LocalBackend::isLoopbackUrl(cleanUrl, &localPort)) {
        QString bootUrl, bootErr;
        if (!LocalBackend::ensureRunning(&bootUrl, &bootErr, localPort)) {
            if (error != nullptr) *error = bootErr;
            return false;
        }
        cleanUrl = bootUrl;
    }

    const QString oldUrl = remote_->config().baseUrl;
    const bool urlChanged = (remoteBacked_ && oldUrl != cleanUrl);

    travel::net::RemoteConfig cfg = remote_->config();
    cfg.baseUrl = cleanUrl;
    cfg.enabled = true;
    travel::net::RemoteStore probeStore(cfg);
    QString probeErr;
    if (!probeStore.probe(&probeErr)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法连接到 %1：%2").arg(cleanUrl, probeErr);
        }
        return false;
    }

    if (urlChanged && currentUid_ > 0) {
        logout();
    }

    remote_->setConfig(cfg);
    cfg.save();
    travel::net::RemoteStore::setGlobalOverride(cleanUrl);
    remoteBacked_ = true;

    QVector<travel::net::RemoteUserSummary> summaries;
    if (users_ != nullptr && remote_->listUsers(&summaries)) {
        users_->clear();
        for (const auto& s : summaries) {
            ts::ArrayList<std::string> tags;
            for (const QString& t : s.interests) tags.pushBack(t.toStdString());
            users_->upsertProfile(
                s.uid, s.name.toStdString(), tags, ts::ArrayList<int>(), ts::ArrayList<int>(),
                s.role == QStringLiteral("admin") ? ts::UserRole::kAdmin : ts::UserRole::kUser);
        }
    }

    emit remoteBackendChanged(true, cleanUrl);
    emit usersChanged();
    return true;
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

    // 离线模式下用户输入「admin」（或本地后端已在 127.0.0.1:8710 运行但尚未连接）时，
    // 自动拉起/接入本地后端，确保输入 admin / admin123456 开箱即用进入完整管理员模式。
    if (!remoteBacked_ && remote_ != nullptr && users_ != nullptr &&
        users_->findByName(user.toStdString()) == nullptr) {
        const QString envAdmin = qEnvironmentVariable("TS_ADMIN_USER", QStringLiteral("admin")).trimmed();
        const bool isAdminLogin = (user.compare(QStringLiteral("admin"), Qt::CaseInsensitive) == 0) ||
                                  (!envAdmin.isEmpty() && user == envAdmin);
        if (isAdminLogin || LocalBackend::isRunning()) {
            QString bootErr;
            if (connectLocalBackend(&bootErr)) {
                // 已切换为 remoteBacked_ = true，继续走下方服务端 PBKDF2 校验
            } else if (user == QLatin1String("admin") && password == QLatin1String("admin123456")) {
                // 极端无 Python 环境兜底：仅在内存中补建 admin 管理员，不改写 data/users/users.csv
                int adminUid = -1;
                if (users_->registerUser("admin", "admin123456", &adminUid) == ts::UserResult::Ok) {
                    users_->setRole(adminUid, ts::UserRole::kAdmin);
                }
            }
        }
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
    const int oldUid = currentUid_;
    // 显式退出即撤销本机免登录与服务端会话令牌：否则关掉窗口再打开又会自动进来
    forgetRememberedAccount();
    if (remote_ != nullptr) {
        remote_->forgetToken(oldUid);
        remote_->setSessionUid(-1);
    }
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
    if (remoteBacked_ && remote_ != nullptr) {
        QString remoteError;
        if (!remote_->changePassword(currentUid_, oldPassword, newPassword, &remoteError)) {
            if (error != nullptr) *error = remoteError;
            return false;
        }
        if (const ts::UserRecord* me = currentUser()) clearFailure(toQt(me->name));
        if (error != nullptr) error->clear();
        return true;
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
    // 免登录令牌是按「盐 + 口令摘要」派生的，换盐后旧令牌已失效；若本机记着账号则重签一枚
    if (hasRememberedAccount()) rememberAccount();
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::resetPasswordFor(int uid, const QString& newPassword, QString* error) {
    if (!isAdmin()) {
        if (error != nullptr) *error = QStringLiteral("需要管理员权限");
        return false;
    }
    if (remoteBacked_ && remote_ != nullptr) {
        QString remoteError;
        if (!remote_->resetPassword(uid, newPassword, &remoteError)) {
            if (error != nullptr) *error = remoteError;
            return false;
        }
        if (error != nullptr) error->clear();
        return true;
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
    if (remoteBacked_ && remote_ != nullptr) {
        QString remoteError;
        if (!remote_->deleteUser(uid, &remoteError)) {
            if (error != nullptr) *error = remoteError;
            return false;
        }
    }
    // 先取头像路径（删号后用户表里就查不到了），删号成功后顺手清掉 PNG，避免留孤儿文件
    const QString avatarPath = avatarPathFor(uid);
    if (!users_->removeUser(uid)) {
        if (error != nullptr) *error = QStringLiteral("删除失败：账号不存在，或它是最后一个管理员");
        return false;
    }
    if (!avatarPath.isEmpty()) QFile::remove(avatarPath);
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
    if (remoteBacked_ && remote_ != nullptr) {
        QString remoteError;
        const QString roleStr = admin ? QStringLiteral("admin") : QStringLiteral("user");
        if (!remote_->setRole(uid, roleStr, &remoteError)) {
            if (error != nullptr) *error = remoteError;
            return false;
        }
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

// ---------------------------------------------------------------------------
// 头像：<users 目录>/avatars/u<uid>.png，文件名直接由 uid 推出
//
// 为什么不写进 users.csv：服务器模式下启动会用服务端画像整体重建内存用户表
// （见 MemberBMainWindow::loadServerData 的 users_.clear()），账号表里的头像字段
// 会被抹掉；而头像是「本机资产」，本来也不适合塞进账号表。按 uid 找文件最稳：
// 服务器同步、离线回退、换 CSV 都不影响。
// ---------------------------------------------------------------------------
namespace {
constexpr int kAvatarSide = 256;  // 落盘边长（界面最大显示 78px，2x 屏也够）

QDir avatarDirFor(const QString& usersPath) {
    return QDir(QFileInfo(usersPath).absolutePath() + QStringLiteral("/avatars"));
}
}  // namespace

QString UserSession::avatarPathFor(int uid) const {
    if (uid <= 0 || usersPath_.isEmpty()) return QString();
    const QString path = avatarDirFor(usersPath_).absoluteFilePath(
        QStringLiteral("u%1.png").arg(uid));
    return QFileInfo::exists(path) ? path : QString();
}

bool UserSession::setAvatar(const QImage& image, QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录");
        return false;
    }
    if (image.isNull()) {
        if (error != nullptr) *error = QStringLiteral("图片读不出来，换一张试试");
        return false;
    }

    QDir dir = avatarDirFor(usersPath_);
    if (!dir.exists() && !QDir().mkpath(dir.absolutePath())) {
        if (error != nullptr) *error = QStringLiteral("无法创建头像目录：%1").arg(dir.absolutePath());
        return false;
    }

    // 居中裁正方形再缩放：界面按圆形显示，正方形原图不会变形
    const int side = qMin(image.width(), image.height());
    const QImage square =
        image.copy((image.width() - side) / 2, (image.height() - side) / 2, side, side)
            .scaled(kAvatarSide, kAvatarSide, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    const QString path = dir.absoluteFilePath(QStringLiteral("u%1.png").arg(currentUid_));
    const QString tmpPath = path + QStringLiteral(".tmp");
    if (!square.save(tmpPath, "PNG")) {
        if (error != nullptr) *error = QStringLiteral("头像写入失败：%1").arg(tmpPath);
        return false;
    }
    // Windows 上 rename 不能覆盖已存在的文件，先删目标再改名
    QFile::remove(path);
    if (!QFile::rename(tmpPath, path)) {
        if (error != nullptr) *error = QStringLiteral("头像替换失败：%1").arg(path);
        return false;
    }

    if (remoteBacked_ && remote_ != nullptr) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            QString syncErr;
            remote_->uploadAvatar(currentUid_, f.readAll(), &syncErr);
        }
    }

    emit profileChanged(currentUid_);
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::clearAvatar(QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录");
        return false;
    }
    const QString path = avatarPathFor(currentUid_);
    if (!path.isEmpty() && !QFile::remove(path)) {
        if (error != nullptr) *error = QStringLiteral("头像文件删除失败：%1").arg(path);
        return false;
    }
    if (remoteBacked_ && remote_ != nullptr) {
        QString syncErr;
        remote_->deleteAvatar(currentUid_, &syncErr);
    }
    emit profileChanged(currentUid_);
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::setInterests(const QStringList& tags, QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录");
        return false;
    }
    ts::ArrayList<std::string> list;
    QStringList cleaned;
    for (const QString& tag : tags) {
        const QString trimmed = tag.trimmed();
        if (!trimmed.isEmpty()) {
            list.pushBack(trimmed.toStdString());
            cleaned.append(trimmed);
        }
    }
    if (!users_->setInterests(currentUid_, list)) {
        if (error != nullptr) *error = QStringLiteral("兴趣标签保存失败");
        return false;
    }
    persistQuietly();
    emit interestsChanged(currentUid_);
    emit profileChanged(currentUid_);
    if (remoteBacked_ && remote_ != nullptr) {
        QString syncError;
        if (!remote_->pushInterests(currentUid_, cleaned, &syncError)) {
            if (error != nullptr) {
                *error = QStringLiteral("本地已保存，但同步服务器失败：%1").arg(syncError);
            }
            return false;
        }
    }
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::toggleFavorite(int poiUid, QString* error) {
    if (currentUid_ <= 0) {
        if (error != nullptr) *error = QStringLiteral("请先登录后再收藏");
        return false;
    }
    const bool nowFavorite = !users_->isFavorite(currentUid_, poiUid);
    if (nowFavorite) {
        users_->addFavorite(currentUid_, poiUid);
    } else {
        users_->removeFavorite(currentUid_, poiUid);
    }
    persistQuietly();
    emit profileChanged(currentUid_);
    if (remoteBacked_ && remote_ != nullptr) {
        QString syncError;
        if (!remote_->pushFavorite(currentUid_, poiUid, nowFavorite, &syncError)) {
            if (error != nullptr) {
                *error = QStringLiteral("收藏已存本地，但同步服务器失败：%1").arg(syncError);
            }
            return false;
        }
    }
    if (error != nullptr) error->clear();
    return true;
}

bool UserSession::recordVisit(int poiUid, QString* error) {
    if (currentUid_ <= 0) return false;
    users_->recordVisit(currentUid_, poiUid);
    persistQuietly();
    emit profileChanged(currentUid_);
    if (remoteBacked_ && remote_ != nullptr) {
        QString syncError;
        if (!remote_->pushVisit(currentUid_, poiUid, &syncError)) {
            if (error != nullptr) *error = syncError;
            return false;
        }
    }
    if (error != nullptr) error->clear();
    return true;
}

// ---------------------------------------------------------------------------
// 记住用户名
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// 记住账号：同一设备下次自动登录（只存令牌，不存明文口令）
// ---------------------------------------------------------------------------
QString UserSession::localRememberToken(const ts::UserRecord& record) const {
    // 令牌把「账号表路径 + uid + 用户名 + 盐 + 口令摘要」绑在一起：
    // 改口令会 deriveSalt 换盐，摘要随之变化，旧令牌自然对不上。
    const QString seed = QStringLiteral("%1|%2|%3|%4|%5|%6")
                             .arg(machineSecret(), usersPath_)
                             .arg(record.uid)
                             .arg(toQt(record.name), toQt(record.salt), toQt(record.passwordHash));
    return QString::fromLatin1(
        QCryptographicHash::hash(seed.toUtf8(), QCryptographicHash::Sha256).toHex());
}

void UserSession::rememberAccount() {
    if (!isLoggedIn()) return;
    const ts::UserRecord* me = currentUser();
    if (me == nullptr) return;

    const bool remoteRecord = remoteBacked_ && remote_ != nullptr;
    QString token;
    if (remoteRecord) {
        token = remote_->tokenFor(me->uid);
        // 服务端没发令牌（或已过期被清），就不写免登录，避免留一条永远验证不过的记录
        if (token.isEmpty()) return;
    } else {
        token = localRememberToken(*me);
    }

    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.setValue(QString::fromUtf8(kAutoUidKey), me->uid);
    settings.setValue(QString::fromUtf8(kAutoNameKey), toQt(me->name));
    settings.setValue(QString::fromUtf8(kAutoTokenKey), token);
    settings.setValue(QString::fromUtf8(kAutoRemoteKey), remoteRecord);
    settings.setValue(QString::fromUtf8(kAutoExpireKey),
                      QDateTime::currentSecsSinceEpoch() + qint64(kRememberDays) * 86400);
    settings.sync();
}

void UserSession::forgetRememberedAccount() {
    clearRememberRecord();
}

void UserSession::clearRememberedAccount() {
    clearRememberRecord();
}

int UserSession::rememberedUid() const {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    const int uid = settings.value(QString::fromUtf8(kAutoUidKey), -1).toInt();
    const QString token = settings.value(QString::fromUtf8(kAutoTokenKey)).toString();
    const qint64 expires = settings.value(QString::fromUtf8(kAutoExpireKey), 0).toLongLong();
    if (uid <= 0 || token.isEmpty()) return -1;
    if (expires > 0 && QDateTime::currentSecsSinceEpoch() > expires) return -1;
    return uid;
}

bool UserSession::hasRememberedAccount() const { return rememberedUid() > 0; }

bool UserSession::rememberAccountOptIn() const {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    return settings.value(QString::fromUtf8(kAutoOptInKey), true).toBool();
}

void UserSession::setRememberAccountOptIn(bool on) {
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    settings.setValue(QString::fromUtf8(kAutoOptInKey), on);
    settings.sync();
}

bool UserSession::tryAutoLogin(QString* error) {
    if (users_ == nullptr) {
        if (error != nullptr) *error = QStringLiteral("用户服务未初始化");
        return false;
    }
    QSettings settings(QString::fromUtf8(kSettingsOrg), QString::fromUtf8(kSettingsApp));
    const int uid = settings.value(QString::fromUtf8(kAutoUidKey), -1).toInt();
    const QString name = settings.value(QString::fromUtf8(kAutoNameKey)).toString().trimmed();
    const QString token = settings.value(QString::fromUtf8(kAutoTokenKey)).toString();
    const bool remoteRecord = settings.value(QString::fromUtf8(kAutoRemoteKey), false).toBool();
    const qint64 expires = settings.value(QString::fromUtf8(kAutoExpireKey), 0).toLongLong();

    if (uid <= 0 || token.isEmpty()) return false;
    if (expires > 0 && QDateTime::currentSecsSinceEpoch() > expires) {
        forgetRememberedAccount();
        if (error != nullptr) {
            *error = QStringLiteral("上次免登录已超过 %1 天，请重新登录").arg(kRememberDays);
        }
        return false;
    }

    if (remoteRecord) {
        if (!remoteBacked_ || remote_ == nullptr) {
            // 服务器不可达：保留记录，下次联网再试；本次退回登录页（不拿本地快照顶替）
            if (error != nullptr) *error = QStringLiteral("服务器暂不可达，无法校验免登录令牌");
            return false;
        }
        remote_->rememberToken(uid, token);
        remote_->setSessionUid(uid);
        QString pullError;
        if (!pullRemoteProfile(remote_, users_, uid, &pullError)) {
            remote_->forgetToken(uid);
            remote_->setSessionUid(-1);
            forgetRememberedAccount();
            if (error != nullptr) *error = QStringLiteral("免登录令牌已失效：%1").arg(pullError);
            return false;
        }
        const ts::UserRecord* record = users_->findByUid(uid);
        if (record == nullptr || toQt(record->name) != name) {
            remote_->forgetToken(uid);
            remote_->setSessionUid(-1);
            forgetRememberedAccount();
            if (error != nullptr) *error = QStringLiteral("账号资料已变化，请重新登录");
            return false;
        }
        rememberUserName(name);
        setCurrentUser(uid, false);
        emit usersChanged();
        if (error != nullptr) error->clear();
        return true;
    }

    // 本地记录：服务器托管时不能用本地摘要绕过服务端校验
    if (remoteBacked_) return false;
    const ts::UserRecord* record = users_->findByUid(uid);
    if (record == nullptr || toQt(record->name) != name ||
        localRememberToken(*record) != token) {
        forgetRememberedAccount();
        if (error != nullptr) {
            *error = QStringLiteral("本地账号已变化（可能修改过口令），请重新登录");
        }
        return false;
    }
    rememberUserName(name);
    setCurrentUser(uid, false);
    if (error != nullptr) error->clear();
    return true;
}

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
