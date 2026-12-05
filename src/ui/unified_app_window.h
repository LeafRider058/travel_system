// src/ui/unified_app_window.h
// 全局一体化主窗口：左侧现代图标导航栏 + 首页概览 + 热门实景直达 + 旅游前/中/后三大子系统无缝切换
#pragma once

#include <QList>
#include <QMainWindow>
#include <QPushButton>
#include <QStackedWidget>

class MainWindow;
class QLabel;

namespace travel::ui {

class AiChatWidget;
class AuthPage;
class DiaryMainWindow;
class MemberBMainWindow;
class PersonalCenterPage;
class UserSession;

class UnifiedAppWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit UnifiedAppWindow(QWidget* parent = nullptr);

    void switchToPage(int index);
    // 直达个人中心里的「设置」页（本机偏好；截图 / 验收用，--page=6）
    void showSettingsPage();
    // 当前身份中枢（由成员 B 创建）：供需要读取「谁登录了」的外部入口使用
    UserSession* userSession() const { return session_; }
    // 演示 / 验收用登录：委托成员 B 的完整登录流程（本地或服务器，均校验口令）
    bool loginForDemo(const QString& name, const QString& password, bool remember = false);
    // 演示 / 验收：预置地区分类（省名 + 可选市名），同时作用于推荐/查询与实景地图的园区切换
    bool selectRegion(const QString& province, const QString& city = QString());
    // 显示 / 隐藏独立登录页（启动门与「去登录」都走这里）
    void showAuthPage();
    // 登录页初始标签切到注册（截图 / 验收用）
    void showRegisterTab();
    bool enterApp();

private:
    void setupUi();
    // Ctrl+1…6 切页、Ctrl+, 直达设置。挂在构造函数末尾，设置页的「快捷键」卡片据此写文案
    void setupNavigationShortcuts();
    QWidget* createSidebar();
    QWidget* createAccountCard();
    QWidget* createHomePage();
    // 侧栏账号卡：头像 + 名字 + 角色，随 UserSession 变化刷新
    void refreshAccountCard();
    QWidget* createMetricCard(const QString& value,
                              const QString& title,
                              const QString& subtitle,
                              const QString& accentColor);
    QWidget* createJourneyCard(const QString& stepBadge,
                               const QString& title,
                               const QString& desc,
                               const QString& ctaText,
                               const QString& badgeBg,
                               const QString& badgeFg,
                               const QString& btnRole,
                               int targetPageIndex,
                               bool triggerRouteDemo = false);
    QWidget* createQuickSpotCard(const QString& name,
                                 const QString& city,
                                 const QString& tag,
                                 const QString& rating,
                                 const QString& accentColor,
                                 double wgsLat,
                                 double wgsLon,
                                 bool isCampus = false);
    void updateNavSelection(int index);

    QStackedWidget* stack_ = nullptr;
    // 顶层堆栈：0 = 独立登录页（启动门），1 = 主界面（侧栏 + 内容堆栈）
    QStackedWidget* rootStack_ = nullptr;
    AuthPage* authPage_ = nullptr;
    QList<QPushButton*> navButtons_;

    MemberBMainWindow* recommendPage_ = nullptr;
    PersonalCenterPage* personalPage_ = nullptr;
    UserSession* session_ = nullptr;
    QLabel* accountAvatar_ = nullptr;
    QLabel* accountName_ = nullptr;
    QLabel* accountHint_ = nullptr;
    MainWindow* routePage_ = nullptr;
    DiaryMainWindow* diaryPage_ = nullptr;
    AiChatWidget* aiChatPage_ = nullptr;
};

}  // namespace travel::ui
