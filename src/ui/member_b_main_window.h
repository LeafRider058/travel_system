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
#include <QString>
#include <QVector>

#include "common/poi_types.h"
#include "core/poi_query.h"
#include "core/recommend.h"
#include "services/nearby_service.h"
#include "services/route_service.h"
#include "services/user_service.h"
#include "storage/attraction_catalog.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace travel::ui {
class NearbyMapWidget;
}

namespace travel::ui {

class MemberBMainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MemberBMainWindow(QWidget* parent = nullptr);

    // 自检/演示：依次驱动四个 Tab 的关键动作并把每页截图存到 outDir。
    // 仅用于报告配图与自动化验收，不参与正常交互路径。
    void runDemo(const QString& outDir);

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
    void onRegister();
    void onLogin();
    void onLogout();
    void onUserRowClicked(int row, int col);
    void onSaveInterests();
    void onSaveUsersToDisk();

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
    void refreshUserTable();
    void refreshUserBadge();
    void refreshNearbyPoiList();
    void fillRecommendTable(const ts::ArrayList<ts::RecommendItem>& items);
    void updateSpotlightCard(int row);
    void updateQueryDetailCard(int row);
    void updateNearestNearbyCard();
    void onResetQueryFilters();
    void onQuickUserSwitch(int index);
    void setRecommendStatus(const QString& text);
    void setQueryStatus(const QString& text);
    void setNearbyStatus(const QString& text);

    // ---- 后端 ----
    ts::AttractionCatalog catalog_;
    ts::RecommendEngine recommend_;
    ts::PoiQueryEngine queryEngine_;
    ts::NearbyService nearby_;
    ts::RouteService route_;
    ts::UserService users_;
    QString catalogPath_;
    QString usersPath_;
    bool catalogReady_ = false;

    int currentUserId_ = -1;
    QVector<int> recommendUids_;  // 推荐结果行 -> POI uid
    QVector<int> queryUids_;      // 查询结果行 -> POI uid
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
    QTableWidget* recommendTable_ = nullptr;
    QLabel* recommendStatsLabel_ = nullptr;
    QLabel* spotCardTitle_ = nullptr;
    QLabel* spotCardMeta_ = nullptr;
    QLabel* spotCardRating_ = nullptr;
    QLabel* spotCardHeat_ = nullptr;
    QPushButton* spotFavBtn_ = nullptr;
    QPushButton* spotNavBtn_ = nullptr;
    QString currentSpotName_;
    int currentSpotUid_ = -1;

    // ---- Tab 2：查询 ----
    QLineEdit* queryKeywordInput_ = nullptr;
    QComboBox* queryCategoryCombo_ = nullptr;
    QLineEdit* queryRegionInput_ = nullptr;
    QLineEdit* queryTagInput_ = nullptr;
    QDoubleSpinBox* queryMinRatingSpin_ = nullptr;
    QDoubleSpinBox* queryMaxTicketSpin_ = nullptr;
    QCheckBox* queryRequireHoursCheck_ = nullptr;
    QSpinBox* queryLimitSpin_ = nullptr;
    QComboBox* queryModeCombo_ = nullptr;
    QTableWidget* queryTable_ = nullptr;
    QLabel* queryStatsLabel_ = nullptr;
    QLabel* queryDetailTitle_ = nullptr;
    QLabel* queryDetailInfo_ = nullptr;
    QString currentQuerySpotName_;
    int currentQuerySpotUid_ = -1;
    QLineEdit* autocompleteInput_ = nullptr;
    QListWidget* autocompleteList_ = nullptr;

    // ---- Tab 3：周边 ----
    QComboBox* siteCombo_ = nullptr;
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
    QTableWidget* userTable_ = nullptr;
    QLineEdit* registerNameInput_ = nullptr;
    QLineEdit* registerPasswordInput_ = nullptr;
    QLineEdit* loginNameInput_ = nullptr;
    QLineEdit* loginPasswordInput_ = nullptr;
    QLineEdit* interestTagInput_ = nullptr;
    QListWidget* interestList_ = nullptr;
    QListWidget* favoriteList_ = nullptr;
    QListWidget* historyList_ = nullptr;
    QLabel* userStatusLabel_ = nullptr;
};

}  // namespace travel::ui
