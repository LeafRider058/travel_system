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

class AdminConsolePage;
class AiChatWidget;
class AuthPage;
class CommunityHubPage;
class DiaryMainWindow;
class MemberBMainWindow;
class PersonalCenterPage;
class UserSession;
namespace motion {
class SlidingIndicator;
}

class UnifiedAppWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit UnifiedAppWindow(QWidget* parent = nullptr);

    void switchToPage(int index);
    // 直达个人中心里的「设置」页（本机偏好；截图 / 验收用，--page=6）
    void showSettingsPage();
    // 直达旅友广场与互通页（--page=8）
    void showCommunityPage();
    void showCommunityMessagesPage();
    // 直达管理员专属控制中心（仅管理员可用，--page=7）
    void showAdminPage();
    // 当前身份中枢（由成员 B 创建）：供需要读取「谁登录了」的外部入口使用
    UserSession* userSession() const { return session_; }
    // 演示 / 验收用登录：委托成员 B 的完整登录流程（本地或服务器，均校验口令）
    bool loginForDemo(const QString& name, const QString& password, bool remember = false);
    // 演示 / 验收：预置地区分类（省名 + 可选市名），同时作用于推荐/查询与实景地图的园区切换
    bool selectRegion(const QString& province, const QString& city = QString());
    // 显示 / 隐藏独立登录页（启动门与「去登录」都走这里）
    void showAuthPage();
    // 登录页初始标签切到注册或管理员入口（截图 / 验收用）
    void showRegisterTab();
    void showAdminAuthTab();
    // 切换「用户端工作区」与「管理员端工作区」
    void setAdminWorkspaceMode(bool adminMode);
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
    void updateAdminNavSelection(int subTab);
    void updateWorkspaceChrome();

    // ---- 页面按需创建 ----
    // 启动时只建用户一定能看到的页面（首页 + 提供 UserSession 的推荐页），
    // 其余四个等真正切过去再建。实测这四页占启动路径约 500 ms，
    // 而用户在第一屏完全看不到它们。
    QWidget* ensurePage(int index);
    QWidget* pageWidget(int index) const;
    bool anyPageCreating() const;
    void createPage(int index);
    // 首帧稳定后按顺序把其余页预热出来：既不让它们拖慢启动，
    // 也避免用户第一次点「日记 / 对话」时撞上一整段构造停顿。
    void warmUpLazyPages(int next);

    QStackedWidget* stack_ = nullptr;
    // 顶层堆栈：0 = 独立登录页（启动门），1 = 主界面（侧栏 + 内容堆栈）
    QStackedWidget* rootStack_ = nullptr;
    AuthPage* authPage_ = nullptr;
    QStackedWidget* sidebarNavStack_ = nullptr;  // 0 = 纯净用户端导航，1 = 专属管理员端导航
    QList<QPushButton*> navButtons_;
    QList<QPushButton*> adminNavButtons_;
    // 侧栏选中高亮：在导航按钮之间滑动，而不是背景瞬切
    motion::SlidingIndicator* navIndicator_ = nullptr;
    QLabel* brandTitleLbl_ = nullptr;
    QLabel* brandSubLbl_ = nullptr;
    QWidget* adminPreviewBanner_ = nullptr;
    QLabel* adminPreviewLabel_ = nullptr;
    bool adminModeActive_ = false;
    // 首页卡片：第一次进入主界面时错峰淡入
    QList<QWidget*> homeCards_;
    bool homeRevealed_ = false;
    void revealHomeOnce();

    QWidget* homePage_ = nullptr;
    MemberBMainWindow* recommendPage_ = nullptr;
    PersonalCenterPage* personalPage_ = nullptr;
    UserSession* session_ = nullptr;
    QLabel* accountAvatar_ = nullptr;
    QLabel* accountName_ = nullptr;
    QLabel* accountHint_ = nullptr;
    MainWindow* routePage_ = nullptr;
    DiaryMainWindow* diaryPage_ = nullptr;
    AiChatWidget* aiChatPage_ = nullptr;
    CommunityHubPage* communityPage_ = nullptr;
    AdminConsolePage* adminPage_ = nullptr;

    // 页面总数固定为 8（0 首页 / 1 推荐 / 2 导航 / 3 日记 / 4 对话 / 5 个人中心 / 6 旅友广场 / 7 管理后台），
    // 通过 pageWidget(index) + stack_->indexOf(...) 精确映射，不依赖插入顺序。
    static constexpr int kPageCount = 8;
    bool pageCreating_[kPageCount] = {};
};

}  // namespace travel::ui
