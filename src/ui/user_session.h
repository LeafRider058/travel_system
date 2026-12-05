// src/ui/user_session.h
// 界面层身份中枢：把「谁登录了」从某个 Tab 的私有成员提升为全局唯一真相。
//
// 背景：早期版本里 UserService 与 currentUserId_ 只活在「多用户」这一页，
// 切到导航 / 日记 / AI 页就丢失身份；同时用户表点一行就能切成任何人。
// 本类承担三件事：
//   1) 持有唯一 UserService 与当前 uid，任何页面都从这里取身份；
//   2) 登录 / 注册 / 改密 / 删号 / 权限变更后立即原子落盘，不依赖「保存」按钮；
//   3) 把身份变化以信号广播出去，侧栏账号卡与个人中心据此刷新。
//
// 安全取向：只「记住用户名」，不实现免登录 token —— 自动登录等于绕开口令，
// 与「身份切换必须校验口令」的目标冲突。
#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

namespace ts {
class UserService;
struct UserRecord;
}  // namespace ts

namespace travel::net {
class RemoteStore;
}  // namespace travel::net

namespace travel::ui {

class UserSession : public QObject {
    Q_OBJECT

public:
    // users 由调用方（MemberBMainWindow）持有并保证生命周期长于本对象
    UserSession(ts::UserService* users, QString usersPath, QObject* parent = nullptr);

    ts::UserService* service() const { return users_; }
    QString usersPath() const { return usersPath_; }

    int currentUid() const { return currentUid_; }
    bool isLoggedIn() const { return currentUid_ > 0; }
    bool isAdmin() const;
    const ts::UserRecord* currentUser() const;

    // 账号是否由远程服务器托管（口令与账号表以服务端为准）。
    // 此时本地没有口令摘要，改密 / 重置 / 删号 / 改角色无法同步服务端，UI 应禁用。
    bool isRemoteBacked() const { return remoteBacked_; }
    void setRemoteBacked(bool on) { remoteBacked_ = on; }

    // 服务器通道（可为空）。设置后 login / registerAndLogin 在 isRemoteBacked() 为真时
    // 走服务端校验，并把服务端画像回灌进本地 UserService 作为快照。
    // 登录 / 注册只有这一份实现：独立登录页、账号页、演示脚本都调它，避免双份状态。
    void setRemoteStore(travel::net::RemoteStore* store) { remote_ = store; }
    travel::net::RemoteStore* remoteStore() const { return remote_; }

    // 登录：失败时 error 给出原因，remainingAttempts 返回剩余次数（0 表示已锁定）
    bool login(const QString& name, const QString& password, QString* error,
               int* outRemaining = nullptr);

    // 注册并登录：成功返回新 uid，失败返回 -1
    int registerAndLogin(const QString& name, const QString& password, QString* error);

    void logout();

    // 直接设置当前身份。仅限「已通过口令校验」或演示脚本等受信任路径调用；
    // 受信任路径必须自行完成校验，本方法不做口令判断。
    void setCurrentUser(int uid, bool persistNow = false);

    // 个人中心：改自己的口令
    bool changePassword(const QString& oldPassword, const QString& newPassword, QString* error);
    // 管理员：重置他人口令 / 删除账号（服务层不做权限判断，这里补上）
    bool resetPasswordFor(int uid, const QString& newPassword, QString* error);
    bool removeUser(int uid, QString* error);
    bool setRole(int uid, bool admin, QString* error);

    // 兴趣画像
    bool setInterests(const QStringList& tags, QString* error);
    // 收藏 / 足迹（供推荐页联动）
    bool toggleFavorite(int poiUid, QString* error);
    bool recordVisit(int poiUid, QString* error);

    // 落盘：所有变更路径最终都走这里（.tmp -> .bak -> rename 原子写）
    bool persist(QString* error = nullptr);
    bool persistQuietly();

    // 记住上次登录的用户名（只填用户名，不自动登录）
    QString rememberedUserName() const;
    void rememberUserName(const QString& name);
    void forgetUserName();

    int remainingAttempts(const QString& name) const;
    int lockSecondsLeft(const QString& name) const;

    static constexpr int kMaxAttempts = 5;
    static constexpr int kLockSeconds = 30;

signals:
    // uid <= 0 表示退出登录
    void currentUserChanged(int uid);
    // 用户表结构变化（注册 / 删除 / 角色变更）
    void usersChanged();
    // 当前用户的画像 / 收藏 / 足迹变化
    void profileChanged(int uid);

private:
    void bumpFailure(const QString& name);
    void clearFailure(const QString& name);

    ts::UserService* users_ = nullptr;
    QString usersPath_;
    int currentUid_ = -1;
    bool remoteBacked_ = false;
    travel::net::RemoteStore* remote_ = nullptr;
    QHash<QString, int> failures_;
    QHash<QString, qint64> lockedUntil_;
};

}  // namespace travel::ui
