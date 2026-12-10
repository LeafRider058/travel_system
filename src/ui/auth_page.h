// src/ui/auth_page.h
// 独立的登录 / 注册界面。
//
// 背景：登录表单原先挤在「多用户与兴趣画像」页右栏，账号总览与登录表单互相抢空间，
// 新用户第一眼看到的是别人的账号表而不是「登录」。本类把登录 / 注册抽成一整个
// 独立界面：左侧品牌面板说明产品，右侧登录 / 注册切换卡片。
//
// 定位：它既是启动门（未登录先看到它，可「先逛逛」以游客身份进入），也是
// 账号页 / 个人中心「去登录」的目标页。登录逻辑全部委托 UserSession，
// 本类不碰 UserService、不自己校验口令，避免出现第二套状态。
#pragma once

#include <QString>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;

namespace travel::ui {

class UserSession;

class AuthPage : public QWidget {
    Q_OBJECT

public:
    explicit AuthPage(UserSession* session, QWidget* parent = nullptr);

    // 重新同步身份条、记住的用户名、托管文案（登录 / 登出后调用）
    void refresh();

    // 底部跳过按钮的文案；传空字符串则隐藏（对话框模式下不提供「先逛逛」）
    void setSkipText(const QString& text);

    bool isLoggedIn() const;
    void focusLogin();
    void showLoginTab();
    void showRegisterTab();
    void showAdminTab();

    // 供演示 / 验收脚本：填入账号口令并提交，返回是否登录成功。
    // remember=true 时与用户勾选「记住账号」等价（用于验证下次启动自动登录）。
    bool loginWith(const QString& name, const QString& password, bool remember = false);

signals:
    // 用户端登录或注册成功（账号已就绪）
    void authenticated();
    // 管理员专属入口鉴权成功，进入独立管理员工作台
    void adminAuthenticated();
    // 点「先逛逛（游客身份）」/「返回主界面」
    void skipRequested();

private:
    QWidget* createBrandPanel();
    QWidget* createFormPanel();
    QWidget* createLoginForm();
    QWidget* createRegisterForm();
    QWidget* createAdminForm();
    QPushButton* createPasswordEye(QLineEdit* passwordInput);

    void doLogin();
    void doRegister();
    void doAdminLogin();
    void switchTab(int index);

    void showLoginError(const QString& text, QLineEdit* field);
    void clearLoginError();
    void showRegisterError(const QString& text, QLineEdit* field);
    void clearRegisterError();
    void showAdminError(const QString& text, QLineEdit* field);
    void clearAdminError();
    void clearFieldStyles();
    void updateIdentityBanner();
    void updateRegisterHint(const QString& name);

    UserSession* session_ = nullptr;

    QStackedWidget* forms_ = nullptr;
    QPushButton* loginTabBtn_ = nullptr;
    QPushButton* registerTabBtn_ = nullptr;
    QPushButton* adminTabBtn_ = nullptr;
    QPushButton* skipBtn_ = nullptr;
    QLabel* remoteNote_ = nullptr;

    QLabel* identityLabel_ = nullptr;
    QLineEdit* loginNameInput_ = nullptr;
    QLineEdit* loginPasswordInput_ = nullptr;
    QPushButton* loginEyeBtn_ = nullptr;
    QLabel* loginErrorLabel_ = nullptr;
    QCheckBox* rememberNameCheck_ = nullptr;
    QPushButton* loginBtn_ = nullptr;

    QLineEdit* registerNameInput_ = nullptr;
    QLineEdit* registerPasswordInput_ = nullptr;
    QLineEdit* registerConfirmInput_ = nullptr;
    QPushButton* registerEyeBtn_ = nullptr;
    QLabel* registerHintLabel_ = nullptr;
    QLabel* registerErrorLabel_ = nullptr;
    QPushButton* registerBtn_ = nullptr;

    QLineEdit* adminNameInput_ = nullptr;
    QLineEdit* adminPasswordInput_ = nullptr;
    QPushButton* adminEyeBtn_ = nullptr;
    QLabel* adminErrorLabel_ = nullptr;
    QPushButton* adminLoginBtn_ = nullptr;
};

}  // namespace travel::ui
