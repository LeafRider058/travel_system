// src/ui/personal_center_page.h
// 个人中心：账号资料、兴趣画像、收藏与足迹、口令修改、本机设置，以及管理员可见的用户管理。
//
// 设计取向：
//   1) 所有数据都从 UserSession 取，本页不缓存「谁登录了」，避免与其它页面不一致；
//   2) 只读展示为主，写操作全部走 session（session 负责权限判断 + 原子落盘 + 广播）；
//   3) 未登录时给一个明确的入口，而不是把空表格摊在用户面前。
#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;
class QTableWidget;

namespace ts {
class AttractionCatalog;
}

namespace travel::ui {

class UserSession;

class PersonalCenterPage : public QWidget {
    Q_OBJECT

public:
    explicit PersonalCenterPage(UserSession* session, QWidget* parent = nullptr);

    // 景点目录用于把收藏 / 足迹里的 POI uid 翻成名字
    void setCatalog(const ts::AttractionCatalog* catalog);

public slots:
    // 身份变化、资料变化后整体刷新
    void refresh();
    // 直达设置页（侧栏 / 命令行走 --page=6 时用得上）
    void showSettingsPage();

signals:
    void loginRequested();                        // 未登录态「去登录」
    void openSpotRequested(const QString& name);  // 收藏 / 足迹双击

private:
    QWidget* buildLoggedOutPage();
    QWidget* buildLoggedInPage();
    QWidget* buildSettingsPage();
    QWidget* createStatCard(QLabel** valueLabel, const QString& title, const QString& accent);

    void refreshHeader();
    void refreshLists();
    void refreshAdminTable();
    void refreshAdminAvailability();
    // 设置页：本机偏好（开屏 / 界面缩放 / 记住账号 / 数据位置），未登录也可读
    void refreshSettings();

    void onSavePassword();
    void onAddTag();
    void onSaveTags();
    void onRemoveTag(QListWidgetItem* item);
    // 头像：选图 → UserSession 裁成正方形落盘；恢复默认则删文件、回到首字母头像
    void onChangeAvatar();
    void onResetAvatar();
    void onPromote();
    void onDemote();
    void onResetPassword();
    void onDeleteUser();
    int selectedAdminUid() const;

    // 设置页交互
    void onSplashModeChanged(int index);
    void onPreviewSplash();
    void onResetSplashFirstRun();
    void onUiScaleChanged(int index);
    void onThemeModeChanged(int index);
    void onRestartApp();
    void onToggleRemember(bool on);
    void onClearRemembered();
    void onOpenDataDir();
    void onResetSettings();

    UserSession* session_ = nullptr;
    const ts::AttractionCatalog* catalog_ = nullptr;

    QStackedWidget* stack_ = nullptr;
    QWidget* loggedOutPage_ = nullptr;
    QWidget* loggedInPage_ = nullptr;
    QWidget* settingsPage_ = nullptr;

    // 头部
    QPushButton* avatarButton_ = nullptr;  // 头像本身可点（点击换图）
    QPushButton* avatarResetBtn_ = nullptr;
    QLabel* avatarStatus_ = nullptr;
    QLabel* nameLabel_ = nullptr;
    QLabel* metaLabel_ = nullptr;
    QLabel* roleBadge_ = nullptr;

    // 统计
    QLabel* statTags_ = nullptr;
    QLabel* statFavs_ = nullptr;
    QLabel* statHist_ = nullptr;
    QLabel* statRole_ = nullptr;

    // 资料 / 画像
    QLabel* profileMetaLabel_ = nullptr;
    QLineEdit* tagInput_ = nullptr;
    QListWidget* tagList_ = nullptr;
    QLabel* profileStatus_ = nullptr;

    // 安全
    QLineEdit* oldPwdInput_ = nullptr;
    QLineEdit* newPwdInput_ = nullptr;
    QLineEdit* confirmPwdInput_ = nullptr;
    QLabel* pwdStatus_ = nullptr;
    QPushButton* savePwdBtn_ = nullptr;
    QLabel* pwdHint_ = nullptr;

    // 收藏 / 足迹
    QListWidget* favList_ = nullptr;
    QListWidget* histList_ = nullptr;
    QLabel* favEmptyHint_ = nullptr;
    QLabel* histEmptyHint_ = nullptr;

    // 管理
    QWidget* adminGroup_ = nullptr;
    QTableWidget* adminTable_ = nullptr;
    QLabel* adminStatus_ = nullptr;
    QPushButton* promoteBtn_ = nullptr;
    QPushButton* demoteBtn_ = nullptr;
    QPushButton* resetPwdBtn_ = nullptr;
    QPushButton* deleteBtn_ = nullptr;
    QLabel* adminGuardLabel_ = nullptr;

    // 设置（本机偏好，与账号解耦）
    QLabel* modeBadge_ = nullptr;       // 页头右侧：当前数据源（服务器 / 本机）
    QComboBox* splashModeBox_ = nullptr;
    QLabel* splashHint_ = nullptr;
    QLabel* splashStatus_ = nullptr;
    QPushButton* previewSplashBtn_ = nullptr;
    QComboBox* uiScaleBox_ = nullptr;
    QLabel* uiScaleHint_ = nullptr;
    QLabel* uiScaleStatus_ = nullptr;
    QComboBox* themeModeBox_ = nullptr;
    QLabel* themeHint_ = nullptr;
    QCheckBox* motionCheck_ = nullptr;  // 界面动效开关（ToggleSwitch）
    QCheckBox* rememberCheck_ = nullptr;
    QLabel* rememberHint_ = nullptr;
    QLabel* rememberStatus_ = nullptr;
    QPushButton* clearRememberBtn_ = nullptr;
    QLabel* dataSourceLabel_ = nullptr;  // 服务器模式下的地址 / 本机模式说明
    QLabel* dataPathLabel_ = nullptr;
    QLabel* settingsStatus_ = nullptr;
};

}  // namespace travel::ui
