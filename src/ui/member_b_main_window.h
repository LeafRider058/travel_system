// src/ui/member_b_main_window.h
// 成员 B：Top-K 推荐 / 多关键字查询 / 周边设施查询 / 多用户 的 Qt 6 界面
//
// 四个 Tab 分别对应成员 B 的四项课程功能，全部直接调用自研后端：
//   Tab 1 推荐        —— RecommendEngine（最小堆 / 快排 / 归并三种 Top-K 对比）
//   Tab 2 多关键字查询 —— PoiQueryEngine（Trie + 二元组倒排，附线性扫描对照组）
//   Tab 3 周边设施    —— NearbyService（Early-Exit Dijkstra 的真实路网距离）
//   Tab 4 多用户      —— UserService（注册 / 登录 / 兴趣画像 / 收藏 / 浏览历史）
//
// 界面只做数据搬运与展示，不含任何排序/检索算法，保证课程考核点都在后端库里。
#pragma once

#include <QMainWindow>
#include <QTabWidget>
#include <QHash>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

#include "common/poi_types.h"
#include "core/poi_query.h"
#include "core/recommend.h"
#include "services/nearby_service.h"
#include "services/route_service.h"
#include "services/user_service.h"
#include "storage/attraction_catalog.h"
#include "remote_store.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;

namespace travel::ui {
class NearbyMapWidget;
class SpotPreviewCard;
class UserSession;
}

namespace travel::ui {

class MemberBMainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MemberBMainWindow(QWidget* parent = nullptr);

    // 自检/演示：依次驱动四个 Tab 的关键动作并把每页截图存到 outDir。
    // 仅用于报告配图与自动化验收，不参与正常交互路径。
    void runDemo(const QString& outDir);

    // ---- 身份中枢（供统一外壳与个人中心共用） ----
    UserSession* userSession() const { return session_; }
    const ts::AttractionCatalog* catalogPtr() const { return catalogReady_ ? &catalog_ : nullptr; }
    // 切到「多用户与兴趣画像」页（个人中心未登录时引导到这里）
    void showUserTab();
    // 切到任意 Tab（0 推荐 / 1 查询 / 2 周边 / 3 多用户）：演示与验收截图用
    void showTab(int index);
    // 按景点名直接展示查询详情（个人中心的收藏 / 足迹双击跳转）
    void focusSpotByName(const QString& name);
    // 外壳把「去登录 / 注册」接到独立登录页；未设置时（--module=memberb 单模块运行）
    // 同一份 AuthPage 会以模态对话框形式弹出，避免出现「无登录入口」的窗口。
    void setAuthLauncher(std::function<void()> launcher) { authLauncher_ = std::move(launcher); }
    // 演示 / 验收：直接走 UserSession 的完整登录（本地或服务器，均校验口令）
    bool loginWithFeedback(const QString& name, const QString& password, bool remember = false);
    // 演示 / 验收：预置地区分类（省名必填，市名可选），返回是否命中
    bool selectRegion(const QString& province, const QString& city = QString());
    // 演示 / 验收：预置推荐页兴趣标签，并立即刷新榜单（地名会自动转成地区筛选）
    void setInterestKeyword(const QString& text);

protected:
    bool eventFilter(QObject* obj, QEvent* event) override;

signals:
    void navigateToSiteRequested(const QString& siteName,
                                 const QString& region,
                                 double wgsLat,
                                 double wgsLon,
                                 bool isCampus);

private slots:
    // Tab 1：推荐
    void onRecommend();
    void onBumpHeat();
    void onToggleFavorite();
    void onRecommendRowClicked(int row, int col);

    // Tab 2：多关键字查询
    void onQuery();
    void onAutoComplete();
    void onQueryRowClicked(int row, int col);

    // Tab 3：周边设施
    void onSiteChanged(int index);
    void onNearbyQuery();

    // Tab 4：多用户
    void onLogout();
    void onUserRowClicked(int row, int col);
    void onSaveInterests();
    void onSaveUsersToDisk();
    // 「去登录 / 注册」：交给外壳切到独立登录页；单模块运行时退化为弹窗
    void onAuthRequested();

private:
    void setupUi();
    QWidget* createRecommendTab();
    QWidget* createQueryTab();
    QWidget* createNearbyTab();
    QWidget* createUserTab();

    void loadBackendData();
    QString resolveDataPath(const QString& relative) const;

    ts::UserInterest currentInterest() const;
    int currentUserId() const { return currentUserId_; }

    // ---- 地区分类（省 → 市）----
    // 一次扫描 459 条真实景点，按 "省 市" 拆出层级目录；查询、推荐与园区切换共用。
    void rebuildRegionIndex();
    // 用地区目录填「省 / 市」两个级联下拉；province 的 currentData 是省名，city 是市名。
    void fillRegionCombos(QComboBox* province, QComboBox* city);
    void syncCityCombo(QComboBox* province, QComboBox* city);
    // 当前选中的地区过滤值：优先市，其次省，都未选返回空串
    QString regionFilterOf(QComboBox* province, QComboBox* city) const;
    // 兴趣框里直接输「上海」「杭州」时按地区理解：自动切到对应地区并返回 true。
    // 返回 true 表示输入框已被消费（地名已从标签里移除），避免再把地名当兴趣词加权。
    bool applyRegionKeyword(QString* consumed);
    // 在地区目录里找省市：支持「上海市」「浙江省」这类带后缀的写法，返回是否命中
    bool locateRegion(const QString& keyword, QString* province, QString* city) const;
    // 按地区把候选集换成子集（全部地区则还原 459 条）
    void applyRecommendRegionFilter();
    // 周边页的园区下拉：按地区（城市）过滤 220 个内置园区
    void rebuildNearbySiteCombo(int keepSiteIndex);

    // 由 session 的 currentUserChanged 驱动：同步画像输入、表格、徽标与推荐
    void applySessionUser(int uid);
    // 统一的身份变更入口：有 session 走 session（会回调 applySessionUser），否则本地生效
    void commitUserChange(int uid);
    void setInlineError(QLabel* label, QLineEdit* field, const QString& text);
    void clearInlineError(QLabel* label, QLineEdit* field);
    // 右栏账号摘要卡（头像 / 名字 / 角色 / 计数）
    void refreshAccountSummary();
    void refreshUserTable();
    void refreshUserBadge();
    void refreshNearbyPoiList();
    void fillRecommendTable(const ts::ArrayList<ts::RecommendItem>& items, int preferredUid = -1);
    void updateSpotlightCard(int row);
    void updateQueryDetailCard(int row);
    void showSpotFullDetailDialog(int uid);
    void renderQueryTable();
    void syncQueryQuickPills();
    void setupSpotHoverPreview();
    void triggerSpotHoverPreview();
    void cancelSpotHoverPreview();
    void updateNearestNearbyCard();
    void onResetQueryFilters();
    void onQuickUserSwitch(int index);
    void setRecommendStatus(const QString& text);
    void setQueryStatus(const QString& text);
    void setNearbyStatus(const QString& text);

    // ---- 服务器存储（多用户）----
    // 服务器可用时，登录/注册/画像/收藏/足迹全部写服务器；不可用时退回本地 CSV。
    void refreshUsersFromServer();
    void syncProfileToServer(int uid);
    void syncFavoriteToServer(int uid, int poiUid, bool on);
    void syncVisitToServer(int uid, int poiUid);
    void reportStorageMode(const QString& action, const QString& serverError);

    // ---- 后端 ----
    ts::AttractionCatalog catalog_;
    // 省 -> (市 -> 景点数)，按省名、市名的字典序排列，供下拉框直接遍历
    QMap<QString, QMap<QString, int>> regionTree_;
    ts::RecommendEngine recommend_;
    ts::PoiQueryEngine queryEngine_;
    ts::NearbyService nearby_;
    ts::RouteService route_;
    ts::UserService users_;
    QString catalogPath_;
    QString usersPath_;
    bool catalogReady_ = false;

    // 服务器存储状态：remoteReady_ 为 true 时以服务器为准，否则退回本地 CSV
    travel::net::RemoteStore remote_;
    bool remoteReady_ = false;
    QString remoteStatus_;
    // 服务器只回公开摘要（uid/名字/兴趣/计数），不泄露他人收藏明细。
    // 列表按摘要渲染，这里缓存计数，避免把「0 / 0」当成真实数据展示。
    QHash<int, QPair<int, int>> remoteCounts_;  // uid -> (收藏数, 历史数)  // 供界面提示的服务器状态描述

    int currentUserId_ = -1;
    QVector<int> recommendUids_;  // 推荐结果行 -> POI uid
    QVector<int> queryRawUids_;   // 后端返回原始命中 uid 顺序（供前端切换排序即时重排）
    QVector<int> queryUids_;      // 查询结果当前展示行 -> POI uid
    QVector<int> nearbyNodeIds_;  // 周边结果行 -> 路网节点

    // ---- 顶部栏 ----
    QTabWidget* tabs_ = nullptr;
    QComboBox* quickUserCombo_ = nullptr;
    QLabel* userBadge_ = nullptr;
    bool syncingUserCombo_ = false;

    // ---- Tab 1：推荐 ----
    QComboBox* recommendAlgoCombo_ = nullptr;
    QSpinBox* recommendKSpin_ = nullptr;
    QLineEdit* recommendInterestInput_ = nullptr;
    QComboBox* recommendProvinceCombo_ = nullptr;
    QComboBox* recommendCityCombo_ = nullptr;
    QTableWidget* recommendTable_ = nullptr;
    QLabel* recommendStatsLabel_ = nullptr;
    QLabel* spotCardTitle_ = nullptr;
    QLabel* spotCardMeta_ = nullptr;
    QLabel* spotCardSummary_ = nullptr;
    QLabel* spotCardRating_ = nullptr;
    QLabel* spotCardHeat_ = nullptr;
    QPushButton* spotDetailBtn_ = nullptr;
    QPushButton* spotFavBtn_ = nullptr;
    QPushButton* spotNavBtn_ = nullptr;
    QList<QPushButton*> recommendSceneBtns_;
    QString currentSpotName_;
    int currentSpotUid_ = -1;

    // ---- Tab 2：查询 ----
    QLineEdit* queryKeywordInput_ = nullptr;
    QComboBox* queryCategoryCombo_ = nullptr;
    // 地区分类（省 / 市 级联），替代原先的自由文本地区输入
    QComboBox* queryProvinceCombo_ = nullptr;
    QComboBox* queryCityCombo_ = nullptr;
    QLineEdit* queryTagInput_ = nullptr;
    QDoubleSpinBox* queryMinRatingSpin_ = nullptr;
    QDoubleSpinBox* queryMaxTicketSpin_ = nullptr;
    QCheckBox* queryRequireHoursCheck_ = nullptr;
    QCheckBox* queryInResultCheck_ = nullptr;
    QLabel* queryLockBadge_ = nullptr;
    QPushButton* queryClearLockBtn_ = nullptr;
    QVector<int> lockedQueryUids_;  // 开启「在结果中继续查询」时锁定的上一轮结果集合
    QSpinBox* queryLimitSpin_ = nullptr;
    QComboBox* queryModeCombo_ = nullptr;
    QTableWidget* queryTable_ = nullptr;
    QLabel* queryStatsLabel_ = nullptr;
    QLabel* queryResultBadge_ = nullptr;
    QLabel* queryDetailTitle_ = nullptr;
    QLabel* queryDetailInfo_ = nullptr;
    QLabel* queryDetailCatBadge_ = nullptr;
    QLabel* queryDetailRegionBadge_ = nullptr;
    QLabel* queryDetailTicketBadge_ = nullptr;
    QLabel* queryDetailHoursBadge_ = nullptr;
    QLabel* queryDetailRatingBadge_ = nullptr;
    QLabel* queryDetailHeatBadge_ = nullptr;
    QPushButton* queryDetailMoreBtn_ = nullptr;
    QPushButton* queryFavBtn_ = nullptr;
    QWidget* queryAdvancedPanel_ = nullptr;
    QPushButton* queryAdvancedToggleBtn_ = nullptr;
    QList<QPushButton*> queryQuickCatBtns_;
    QList<QPushButton*> queryQuickRatingBtns_;
    QList<QPushButton*> querySortBtns_;
    QTimer* queryDebounceTimer_ = nullptr;
    int querySortMode_ = 0;  // 0 综合相关 / 1 评分优先 / 2 热度优先 / 3 低价优先
    QString currentQuerySpotName_;
    int currentQuerySpotUid_ = -1;
    QLineEdit* autocompleteInput_ = nullptr;
    QListWidget* autocompleteList_ = nullptr;

    // ---- 词条悬浮 3 秒实景图片预览 ----
    SpotPreviewCard* spotPreviewCard_ = nullptr;
    QTimer* hoverPreviewTimer_ = nullptr;
    QWidget* hoverTargetView_ = nullptr;
    int hoverTargetRow_ = -1;
    QPoint hoverCursorGlobalPos_;
    QRect hoverRowRectGlobal_;

    // ---- Tab 3：周边 ----
    QComboBox* siteCombo_ = nullptr;
    QComboBox* nearbyRegionCombo_ = nullptr;  // 园区切换前先按地区（城市）收窄
    QComboBox* nearbyPoiCombo_ = nullptr;
    QDoubleSpinBox* nearbyRadiusSpin_ = nullptr;
    QComboBox* nearbyCategoryCombo_ = nullptr;
    QComboBox* nearbyModeCombo_ = nullptr;
    QDoubleSpinBox* nearbyClockSpin_ = nullptr;
    QSpinBox* nearbyLimitSpin_ = nullptr;
    QTableWidget* nearbyTable_ = nullptr;
    NearbyMapWidget* nearbyMap_ = nullptr;
    QLabel* nearbyStatsLabel_ = nullptr;
    QLabel* nearestCardTitle_ = nullptr;
    QLabel* nearestCardMeta_ = nullptr;

    // ---- Tab 4：多用户 ----
    UserSession* session_ = nullptr;
    std::function<void()> authLauncher_;  // 为空时「去登录」退化为弹窗
    // 账号摘要卡：登录表单已抽成独立的 AuthPage，这里只留「我是谁 + 去登录」
    QLabel* accountAvatarLabel_ = nullptr;
    QLabel* accountNameLabel_ = nullptr;
    QLabel* accountRoleLabel_ = nullptr;
    QLabel* accountSummaryLabel_ = nullptr;
    QPushButton* authButton_ = nullptr;
    QPushButton* logoutButton_ = nullptr;
    QTableWidget* userTable_ = nullptr;
    QLineEdit* interestTagInput_ = nullptr;
    QListWidget* interestList_ = nullptr;
    QListWidget* favoriteList_ = nullptr;
    QListWidget* historyList_ = nullptr;
    QLabel* userStatusLabel_ = nullptr;
};

}  // namespace travel::ui
