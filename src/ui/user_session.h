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
// 安全取向：
//   * 「记住账号」不保存明文口令。本地模式只存一枚免登录令牌，令牌由
//     「用户名 / uid / 盐 / 口令摘要 / 本机密钥」派生 —— 改口令会换盐，旧令牌立即失效；
//   * 服务器模式存服务端签发的 Bearer token（30 天），启动时用 /api/users/<uid> 验证；
//   * 显式「退出登录」会清掉令牌，避免关掉窗口再打开又自动进去。
#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

class QImage;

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

    // 启动并切换到本地后端服务（http://127.0.0.1:8710），使离线模式可无缝升级为完整前后端模式
    bool connectLocalBackend(QString* error = nullptr);
    // 切换并连接到任意指定的平台后端地址（本机 / 局域网 IP / 云端），并持久化到 config/server.json
    bool connectToServer(const QString& baseUrl, QString* error = nullptr);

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

    // ---- 头像（个人中心）----
    // 图片由界面层挑好（任意尺寸、任意比例），本类负责「居中裁正方形 → 缩到 256 →
    // 存成 data/users/avatars/u<uid>.png」，并把文件名写进用户表第 9 列。
    // 只存路径不存二进制：users.csv 保持可读，换设备/重装后按 uid 仍能找回自己的头像。
    QString avatarPathFor(int uid) const;
    bool setAvatar(const QImage& image, QString* error);
    bool clearAvatar(QString* error);

    // 落盘：所有变更路径最终都走这里（.tmp -> .bak -> rename 原子写）
    bool persist(QString* error = nullptr);
    bool persistQuietly();

    // 记住上次登录的用户名（只填用户名，不自动登录）
    QString rememberedUserName() const;
    void rememberUserName(const QString& name);
    void forgetUserName();

    // ---- 记住账号：同一设备下次启动自动登录 ----
    // 令牌只在本机保存（QSettings），不落 CSV、不含明文口令。
    // 本地模式：令牌 = SHA-256(本机密钥 | 账号表路径 | uid | 用户名 | 盐 | 口令摘要)，
    //           所以改口令 / 换盐 / 换账号表后旧令牌自动失效；
    // 服务器模式：令牌 = 服务端签发的 Bearer token，启动时联网验证（离线则本次不自动登录）。
    void rememberAccount();
    void forgetRememberedAccount();
    // 静态版本：不依赖实例，供 main.cpp 在窗口构造前清理（--forget-login）
    static void clearRememberedAccount();
    bool hasRememberedAccount() const;
    // 本机令牌记的是哪个 uid（<=0 表示没有有效令牌）。用于设置页如实显示
    // 「记住的是不是当前这个人」——换个账号登录但没勾选记住时，旧令牌仍指向前一个人。
    int rememberedUid() const;
    // 用户是否勾选了「记住账号」（默认勾选；取消后下次登录页不再默认勾上）
    bool rememberAccountOptIn() const;
    void setRememberAccountOptIn(bool on);
    // 启动时尝试恢复上次身份；成功返回 true，失败返回 false 并把原因写进 error
    bool tryAutoLogin(QString* error = nullptr);

    int remainingAttempts(const QString& name) const;
    int lockSecondsLeft(const QString& name) const;

    static constexpr int kMaxAttempts = 5;
    static constexpr int kLockSeconds = 30;
    // 免登录令牌有效期（与服务器 30 天一致）
    static constexpr int kRememberDays = 30;

signals:
    // uid <= 0 表示退出登录
    void currentUserChanged(int uid);
    // 用户表结构变化（注册 / 删除 / 角色变更）
    void usersChanged();
    // 当前用户的画像 / 收藏 / 足迹变化
    void profileChanged(int uid);
    // 当前用户的兴趣标签变化（仅兴趣标签变更时通知推荐榜单重算，避免足迹/收藏冲掉当前选中项）
    void interestsChanged(int uid);
    // 后端连接状态变化（如离线态自动拉起本地后端并切换为服务器托管）
    void remoteBackendChanged(bool connected, const QString& baseUrl);

private:
    void bumpFailure(const QString& name);
    void clearFailure(const QString& name);
    // 本地免登录令牌：由账号记录与本机密钥派生，不存储口令
    QString localRememberToken(const ts::UserRecord& record) const;

    ts::UserService* users_ = nullptr;
    QString usersPath_;
    int currentUid_ = -1;
    bool remoteBacked_ = false;
    travel::net::RemoteStore* remote_ = nullptr;
    QHash<QString, int> failures_;
    QHash<QString, qint64> lockedUntil_;
};

}  // namespace travel::ui
