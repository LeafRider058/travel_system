// src/ui/admin_console_page.h
// 管理员专属控制中心（Qt 6 原生界面，对应后端 /api/admin/* 全部能力）
//
// 仅在管理员账号登录后于侧栏可见，提供四大管理板块：
//   1. 用户数据与封禁管理：读取任意用户完整数据（兴趣画像/收藏/足迹/游记/评论）、
//      封禁/禁言/解封账号（支持永久或限时）、改角色、重置密码、删除账号；
//   2. 评论审核与封禁删除：查看全站评论与违禁词命中标记、封禁屏蔽/恢复展示、
//      彻底删除评论及楼中楼、全站违禁词一键扫描与批量处理；
//   3. 评论区违禁词设置：新增/批量添加违禁词（支持禁止发布 block / 自动打码 *** mask）、
//      切换策略、删除词条、实时检测模拟器；
//   4. 操作审计日志：完整追踪全部管理员操作，并支持一键打开独立 Web 管理后台（/admin）。
#pragma once

#include <QVector>
#include <QWidget>

#include "remote_store.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTableWidget;
class QTimer;

namespace ts {
class AttractionCatalog;
}

namespace travel::ui {

class UserSession;

class AdminConsolePage : public QWidget {
    Q_OBJECT

public:
    explicit AdminConsolePage(UserSession* session, QWidget* parent = nullptr);

    void setCatalog(const ts::AttractionCatalog* catalog) { catalog_ = catalog; }

    // 刷新权限门禁与全部管理数据（进入页面或登录身份变化时调用）
    void refreshAll();
    void switchSubTab(int index);
    void openWebAdmin();

signals:
    void loginRequested();
    void diariesChanged();
    void usersChanged();
    void subTabChanged(int index);

private:
    QWidget* createGuardView();
    QWidget* createConsoleView();
    QWidget* createHeaderCard();
    QWidget* createKpiRow();
    QWidget* createUsersTab();
    QWidget* createDiariesTab();
    QWidget* createCommentsTab();
    QWidget* createBannedWordsTab();
    QWidget* createLogsTab();

    bool ensureAdminRemote(travel::net::RemoteStore** outStore, QString* outErr = nullptr) const;
    QString formatPoiName(int poiUid) const;
    QString formatTimestamp(qint64 epoch) const;
    QString formatBanDetail(const QString& status, const QString& reason, qint64 banUntil) const;

    void refreshDashboard();
    void refreshUsers(bool interactive = false);
    void refreshDiaries(bool interactive = false);
    void refreshComments(bool interactive = false);
    void refreshBannedWords(bool interactive = false);
    void refreshLogs();

    // 用户操作
    void onInspectUser();
    void openBanDialogForUser(int uid, const QString& name, const QString& currentStatus);
    void onBanUser();
    void onUnbanUser();
    void onToggleUserRole();
    void onResetUserPassword();
    void onDeleteUser();

    // 游记内容管理
    void onDeleteDiary();

    // 评论操作
    void onHideComment();
    void onRestoreComment();
    void onDeleteComment();
    void onBanCommentAuthor();
    void onScanComments(const QString& action);

    // 违禁词操作
    void onAddBannedWords();
    void onToggleWordMode();
    void onDeleteBannedWord();
    void onTestModeration();

    // 快捷入口
    void onStartLocalBackend();
    void onOpenWebAdmin();
    void pollLiveSync();

    UserSession* session_ = nullptr;
    const ts::AttractionCatalog* catalog_ = nullptr;

    QStackedWidget* rootStack_ = nullptr;
    QLabel* guardTitle_ = nullptr;
    QLabel* guardDesc_ = nullptr;
    QPushButton* guardLoginBtn_ = nullptr;

    QLabel* headerSub_ = nullptr;
    QLabel* serverStatusPill_ = nullptr;

    // KPI 数值标签
    QLabel* kpiUsersVal_ = nullptr;
    QLabel* kpiUsersSub_ = nullptr;
    QLabel* kpiBanVal_ = nullptr;
    QLabel* kpiBanSub_ = nullptr;
    QLabel* kpiCommentsVal_ = nullptr;
    QLabel* kpiCommentsSub_ = nullptr;
    QLabel* kpiWordsVal_ = nullptr;
    QLabel* kpiWordsSub_ = nullptr;

    QTabWidget* tabs_ = nullptr;

    // Tab 1: 用户管理
    QLineEdit* userSearchInput_ = nullptr;
    QComboBox* userStatusCombo_ = nullptr;
    QComboBox* userRoleCombo_ = nullptr;
    QTableWidget* usersTable_ = nullptr;
    QVector<travel::net::RemoteUserSummary> cachedUsers_;

    // Tab 1.5: 游记管理
    QLineEdit* diarySearchInput_ = nullptr;
    QTableWidget* diariesTable_ = nullptr;
    QVector<travel::net::AdminDiaryItem> cachedDiaries_;

    // Tab 2: 评论审核
    QLineEdit* commentSearchInput_ = nullptr;
    QComboBox* commentStatusCombo_ = nullptr;
    QTableWidget* commentsTable_ = nullptr;
    QVector<travel::net::AdminCommentItem> cachedComments_;

    // Tab 3: 违禁词库
    QLineEdit* wordAddInput_ = nullptr;
    QComboBox* wordModeCombo_ = nullptr;
    QComboBox* wordCategoryCombo_ = nullptr;
    QLineEdit* wordTestInput_ = nullptr;
    QLabel* wordTestResult_ = nullptr;
    QTableWidget* wordsTable_ = nullptr;
    QVector<travel::net::AdminBannedWord> cachedWords_;

    // Tab 4: 审计日志
    QComboBox* logActionCombo_ = nullptr;
    QTableWidget* logsTable_ = nullptr;
    QVector<travel::net::AdminAuditLogItem> cachedLogs_;

    // 实时同步心跳
    QNetworkAccessManager* syncNam_ = nullptr;
    QTimer* liveSyncTimer_ = nullptr;
    bool syncProbeInFlight_ = false;
    qint64 lastUsersRev_ = 0;
    qint64 lastCommentsRev_ = 0;
    qint64 lastDiariesRev_ = 0;
    qint64 lastWordsRev_ = 0;
};

}  // namespace travel::ui
