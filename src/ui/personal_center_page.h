// src/ui/personal_center_page.h
// 个人中心：主流社交/生活类 App 风格个人主页、旅行画像、收藏与足迹、我的动态、账号安全与偏好设置。
//
// 设计取向：
//   1) 所有核心身份数据以 UserSession 为唯一真相，写操作全部经由 session 原子落盘并广播；
//   2) 顶部艺术化身份横幅 + 4 枚可点击概览数据卡 + 5 栏滑动分段工作区，告别冗长表单堆叠；
//   3) 兴趣画像支持可视化移除胶囊 + 热门旅行标签一键点选；收藏/足迹展示完整地区/分类/评分并支持一键星标与跳转；
//   4) 未登录态提供精美引导卡，且未登录依然可进入「偏好设置」调整主题、开屏与记住账号。
#pragma once

#include <QVector>
#include <QWidget>
#include <functional>

#include "app_settings.h"
#include "remote_store.h"

class QCheckBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace ts {
class AttractionCatalog;
}

namespace travel::ui {

class PasswordStrengthBar;
class ProfileHeroBanner;
class ProfileStatTile;
class ProfileTabBar;
class ThemeChoiceCard;
class UserSession;

class PersonalCenterPage : public QWidget {
    Q_OBJECT

public:
    explicit PersonalCenterPage(UserSession* session, QWidget* parent = nullptr);

    // 景点目录用于把收藏 / 足迹里的 POI uid 翻成名称、地区、分类与评分
    void setCatalog(const ts::AttractionCatalog* catalog);
    // 离线模式下供「我的动态」读取与删除当前登录游客自己发布的本地游记
    using LocalDiaryListFn = std::function<QVector<travel::net::AdminUserDiaryItem>(int uid, const QString& name)>;
    using LocalDiaryDeleteFn = std::function<bool(int diaryId, int uid, const QString& name)>;
    void setLocalDiaryHandlers(LocalDiaryListFn listFn, LocalDiaryDeleteFn deleteFn);

public slots:
    // 身份变化、资料变化后整体刷新
    void refresh();
    // 直达设置页（侧栏 / 命令行走 --page=6 时使用）
    void showSettingsPage();

signals:
    void loginRequested();                        // 未登录态「去登录」
    void openSpotRequested(const QString& name);  // 收藏 / 足迹跳转查看景点
    void openDiaryRequested(int diaryId);         // 我的动态跳转查看游记
    void diariesChanged();                        // 作者删除游记后通知社区页同步刷新

private:
    QWidget* buildLoggedOutPage();
    QWidget* buildLoggedInPage();
    QWidget* buildPersonaTab();
    QWidget* buildFavoritesTab();
    QWidget* buildHistoryTab();
    QWidget* buildActivityTab();
    QWidget* buildSecurityTab();
    QWidget* buildSettingsPage();

    void refreshHeader();
    void refreshPersonaTab();
    void refreshSpotGrids();
    void refreshActivityTab(bool forceFetch = false);
    void refreshSecurityTab();
    void refreshSettings();
    void syncThemeIcons();

    void applyInterestsChange(const QStringList& newTags, const QString& toastMsg);
    void onAddCustomTag();
    void onTogglePresetTag(const QString& tag);
    void onRemoveTag(const QString& tag);
    void onToggleSpotFavorite(int poiUid);
    void onDeleteMyDiary(int diaryId, const QString& title);

    void onChangeAvatar();
    void onResetAvatar();
    void onQuickToggleTheme();
    void onSavePassword();

    // 设置页交互
    void onSelectThemeMode(AppSettings::ThemeMode mode);
    void onSelectUiScale(AppSettings::UiScale scale);
    void onSelectSplashMode(AppSettings::SplashMode mode);
    void onPreviewSplash();
    void onResetSplashFirstRun();
    void onRestartApp();
    void onToggleRemember(bool on);
    void onClearRemembered();
    void onOpenDataDir();
    void onCopyDataDir();
    void onResetSettings();

    UserSession* session_ = nullptr;
    const ts::AttractionCatalog* catalog_ = nullptr;
    LocalDiaryListFn localDiaryListFn_;
    LocalDiaryDeleteFn localDiaryDeleteFn_;

    QStackedWidget* stack_ = nullptr;
    QWidget* loggedOutPage_ = nullptr;
    QWidget* loggedInPage_ = nullptr;
    QWidget* settingsPage_ = nullptr;

    // 顶部横幅 + 概览卡 + 分段栏
    ProfileHeroBanner* heroBanner_ = nullptr;
    ProfileStatTile* tileTags_ = nullptr;
    ProfileStatTile* tileFavs_ = nullptr;
    ProfileStatTile* tileHist_ = nullptr;
    ProfileStatTile* tileActivity_ = nullptr;
    ProfileTabBar* tabBar_ = nullptr;
    QStackedWidget* subStack_ = nullptr;

    // Tab 0: 旅行档案（兴趣画像 + 近期足迹速览 + 社交摘要）
    QLineEdit* tagInput_ = nullptr;
    QWidget* activeTagsBox_ = nullptr;
    QWidget* presetTagsBox_ = nullptr;
    QLabel* personaTipLabel_ = nullptr;
    QLabel* personaQuotaLabel_ = nullptr;
    QPushButton* clearTagsBtn_ = nullptr;
    QVBoxLayout* recentHistPreviewLayout_ = nullptr;
    QLabel* socialFollowerVal_ = nullptr;
    QLabel* socialFollowingVal_ = nullptr;
    QLabel* socialDiariesVal_ = nullptr;
    QLabel* socialCommentsVal_ = nullptr;
    QLabel* socialSyncNote_ = nullptr;

    // Tab 1: 我的收藏
    QLineEdit* favSearchInput_ = nullptr;
    QLabel* favSummaryLabel_ = nullptr;
    QGridLayout* favGrid_ = nullptr;

    // Tab 2: 浏览足迹
    QLineEdit* histSearchInput_ = nullptr;
    QLabel* histSummaryLabel_ = nullptr;
    QGridLayout* histGrid_ = nullptr;

    // Tab 3: 我的动态（服务端游记与评论）
    QLabel* actSummaryLabel_ = nullptr;
    QPushButton* syncActivityBtn_ = nullptr;
    QVBoxLayout* actDiariesLayout_ = nullptr;
    QVBoxLayout* actCommentsLayout_ = nullptr;
    travel::net::CommunityUserProfile cachedSocialProfile_;
    int cachedSocialUid_ = -1;
    bool hasSocialProfile_ = false;

    // Tab 4: 账号安全
    QLineEdit* oldPwdInput_ = nullptr;
    QLineEdit* newPwdInput_ = nullptr;
    QLineEdit* confirmPwdInput_ = nullptr;
    PasswordStrengthBar* pwdStrengthBar_ = nullptr;
    QLabel* pwdStatus_ = nullptr;
    QPushButton* savePwdBtn_ = nullptr;
    QLabel* pwdHint_ = nullptr;
    QLabel* secAccountName_ = nullptr;
    QLabel* secAccountUid_ = nullptr;
    QLabel* secAccountRole_ = nullptr;
    QLabel* secDataMode_ = nullptr;
    QCheckBox* secRememberSwitch_ = nullptr;

    // 设置页（本机偏好，与账号解耦）
    QPushButton* backBtn_ = nullptr;
    QLabel* modeBadge_ = nullptr;
    ThemeChoiceCard* themeLightCard_ = nullptr;
    ThemeChoiceCard* themeDarkCard_ = nullptr;
    ThemeChoiceCard* themeSystemCard_ = nullptr;
    QLabel* themeHint_ = nullptr;
    QCheckBox* motionCheck_ = nullptr;

    QPushButton* scaleCompactBtn_ = nullptr;
    QPushButton* scaleNormalBtn_ = nullptr;
    QPushButton* scaleComfortBtn_ = nullptr;
    QLabel* uiScaleHint_ = nullptr;
    QPushButton* restartAppBtn_ = nullptr;

    QPushButton* splashFirstBtn_ = nullptr;
    QPushButton* splashAlwaysBtn_ = nullptr;
    QPushButton* splashNeverBtn_ = nullptr;
    QLabel* splashHint_ = nullptr;
    QPushButton* previewSplashBtn_ = nullptr;

    QCheckBox* rememberCheck_ = nullptr;
    QLabel* rememberHint_ = nullptr;
    QPushButton* clearRememberBtn_ = nullptr;

    QLabel* dataSourceLabel_ = nullptr;
    QLabel* dataPathLabel_ = nullptr;
    QPushButton* openDirBtn_ = nullptr;
    QPushButton* copyPathBtn_ = nullptr;
};

}  // namespace travel::ui
