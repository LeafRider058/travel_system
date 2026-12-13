#pragma once

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <string>
#include <vector>

#ifdef HAVE_QT_MULTIMEDIA
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QVideoWidget>
#endif

#include "aigc/aigc_animator.h"
#include "services/diary_service.h"
#include "remote_store.h"

namespace travel::ui {

class ReactionPillButton;
class StarRatingBar;
class UserSession;

class DiaryMainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit DiaryMainWindow(QWidget* parent = nullptr);
    ~DiaryMainWindow() override;
    void setUserSession(UserSession* session);  // 绑定全局登录会话，免去日记页重复登录
    void reloadDiaries();                       // 从服务器重新拉取最新游记与评论（管理后台变更后联动）
    void runAigcDemo();              // 自动切换到 AIGC 页并生成真实 AI 旅游动画（用于演示与截图验收）
    void syncAigcConfigFromSaved();  // 自动同步本地保存的大模型配置并智能识别 AIGC 引擎

private slots:
    void onRefreshRecommend();
    void onTopKRecommend();
    void onUnifiedSearch();
    void onCategoryPillClicked(const QString& categoryKey);
    void onSearchDestination();
    void onExactTitleSearch();
    void onFullTextSearch();
    void onDiaryRowChanged(int row);
    void onSubmitRating();
    // 评论区的点赞 / 点踩 / 回复：富文本里用 href 承载动作，点中后回到这里处理
    void onCommentAnchorClicked(const QUrl& url);
    void onCancelReply();

    void onAddImage();
    void onAddVideo();
    void onPreviewCompression();
    void onPublishDiary();

    void onGenerateAigc();
    void onTogglePlayAigc();
    void onExportAigc();
    void onAigcTick();

    void onRunBenchmarks();

    // 轻量级实时版本号轮询：管理员删评/屏蔽或其他用户发评后自动原地刷新评论区
    void pollLiveSync();

    // 主题切换后重画富文本（内联样式是 QSS 换算器的盲区，必须重新渲染）
    void applyTheme();

private:
    struct CommentActionWidgets {
        ReactionPillButton* likeBtn = nullptr;
        ReactionPillButton* dislikeBtn = nullptr;
        ReactionPillButton* replyBtn = nullptr;
    };

    void setupUi();
    QWidget* createCommunityTab();
    QWidget* createWriteTab();
    QWidget* createAigcTab();
    QWidget* createBenchmarkTab();

    void populateDiaryFeed(const std::vector<DiaryEntry>& entries);
    void updateCategoryPillStyles();
    void showDiaryDetail(const DiaryEntry& entry, bool animate = false);
    void showEmptyDetail(const QString& message);
    // 评论区原生互动组件树：顶层点评 + 楼中楼回复 + 矢量精绘赞/踩/回复动效按钮
    QWidget* buildCommentsSection(const DiaryEntry& entry);
    void updateReplyButtonHighlights();
    QString currentVoterName() const;   // 当前以谁的身份点赞/回复
    void refreshDetailKeepingScroll();  // 投票或同步后原地重绘，滚动位置不跳
    void setReplyTarget(int commentId, const QString& authorName);
    void updateReplyBar();
    void refreshAigcDiarySelector();
    void saveRepository();

    services::DiaryService diaryService_;
    std::string storagePath_;
    std::vector<DiaryEntry> currentDisplayed_;
    int selectedDiaryId_ = -1;
    QString activeCategory_ = QStringLiteral("全部");

    // 服务器存储：日记以服务器为准，本地 TDAT 归档保留为离线回退
    travel::net::RemoteStore remote_;
    UserSession* session_ = nullptr;
    bool remoteReady_ = false;
    QString remoteStatus_;  // 服务器状态描述，供界面提示
    travel::net::RemoteStore* activeRemote();
    const travel::net::RemoteStore* activeRemote() const;
    void syncSessionIdentity();
    void loadDiariesFromServer();
    bool persistDiaryToServer(const DiaryEntry& entry, QString* outError = nullptr);
    // 写操作（发布/评分/点评）需要服务器会话；已登录直接复用全局令牌，未登录再弹口令框。
    // 返回当前登录用户名（离线模式下返回本地用户栏名字）。
    bool ensureServerSession(QString* outName);
    int selectedUserId_ = -1;    // 服务器会话对应的 uid（离线模式为 -1）
    QString selectedUserName_;   // 该 uid 的用户名，用作新日记的作者
    // 当前这份日记数据是按哪个 uid 的视角拉回来的。
    // 登录前后「我投过什么票」完全不同，换了身份就得重新拉一次，
    // 否则赞踩选中态要等下次启动才对。
    int fetchedViewerUid_ = -2;

    // 顶部用户栏
    QComboBox* userCombo_ = nullptr;
    QLineEdit* interestInput_ = nullptr;
    QLabel* statusBadge_ = nullptr;

    // Tab 1: 简洁现代游记社区与可折叠高级算法检索
    QLineEdit* unifiedSearchInput_ = nullptr;
    QComboBox* sortModeCombo_ = nullptr;
    QPushButton* advToggleBtn_ = nullptr;
    QFrame* advSearchDrawer_ = nullptr;
    std::vector<QPushButton*> categoryPills_;
    QSpinBox* topKSpin_ = nullptr;
    QLineEdit* destSearchInput_ = nullptr;
    QLineEdit* exactTitleInput_ = nullptr;
    QComboBox* exactAlgoCombo_ = nullptr;
    QLineEdit* fullTextInput_ = nullptr;
    QComboBox* fullTextAlgoCombo_ = nullptr;
    QLabel* searchStatsLabel_ = nullptr;
    QListWidget* diaryFeedList_ = nullptr;
    QScrollArea* detailScrollArea_ = nullptr;
    QWidget* detailContent_ = nullptr;
    QLineEdit* commentInput_ = nullptr;
    StarRatingBar* starRatingBar_ = nullptr;
    QHash<int, CommentActionWidgets> commentButtons_;
    int activeReplyBtnId_ = 0;
    // 回复模式提示条：正在回复谁、可取消。隐藏时完全不占高度。
    QWidget* replyBar_ = nullptr;
    QLabel* replyLabel_ = nullptr;
    QPushButton* replyCancelBtn_ = nullptr;
    int replyTargetId_ = 0;          // 0 = 普通点评；非 0 = 回复该条评论
    QString replyTargetAuthor_;
    QTabWidget* mainTabs_ = nullptr;

    // Tab 2: 撰写与无损压缩
    QLineEdit* writeTitleInput_ = nullptr;
    QLineEdit* writeDestInput_ = nullptr;
    QLineEdit* writeTagsInput_ = nullptr;
    QComboBox* compressAlgoCombo_ = nullptr;
    QTextEdit* writeContentEdit_ = nullptr;
    QListWidget* mediaList_ = nullptr;
    QLabel* compressionPreviewLabel_ = nullptr;
    std::vector<std::string> pendingImages_;
    std::vector<std::string> pendingVideos_;

    // Tab 3: AIGC 旅游动画 & 内置云端真视频播放器
    QComboBox* aigcDiaryCombo_ = nullptr;
    QComboBox* aigcProviderCombo_ = nullptr;
    QComboBox* aigcModelCombo_ = nullptr;
    QComboBox* aigcStyleCombo_ = nullptr;
    QLineEdit* aigcBaseUrlInput_ = nullptr;
    QLineEdit* aigcApiKeyInput_ = nullptr;
    QLabel* aigcDetectBadge_ = nullptr;
    QPushButton* aigcPullModelsBtn_ = nullptr;
    QProgressBar* aigcProgressBar_ = nullptr;
    QStackedWidget* aigcPlayerStack_ = nullptr;
    QLabel* aigcCanvasLabel_ = nullptr;
#ifdef HAVE_QT_MULTIMEDIA
    QVideoWidget* aigcVideoWidget_ = nullptr;
    QMediaPlayer* aigcMediaPlayer_ = nullptr;
    QAudioOutput* aigcAudioOutput_ = nullptr;
#endif
    QLabel* aigcProviderLabel_ = nullptr;
    QListWidget* storyboardList_ = nullptr;
    QPushButton* playPauseBtn_ = nullptr;
    QPushButton* openVideoBtn_ = nullptr;
    QPushButton* generateBtn_ = nullptr;
    QTimer* animTimer_ = nullptr;
    AigcAnimationResult currentAnim_;
    std::string currentAnimDest_;
    std::string currentAnimStyle_;
    int animFrameIdx_ = 0;
    double animFrameProgress_ = 0.0;
    bool animPlaying_ = false;

    // Tab 4: 性能对比实验台
    QTableWidget* benchTable_ = nullptr;

    // 当前详情页的原始（浅色）HTML，主题切换时据此重新渲染
    QString currentDetailHtml_;

    // 跨端实时同步（异步非阻塞 /api/sync/version 心跳）
    QNetworkAccessManager* syncNam_ = nullptr;
    QTimer* liveSyncTimer_ = nullptr;
    bool syncProbeInFlight_ = false;
    qint64 lastCommentsRev_ = 0;
    qint64 lastDiariesRev_ = 0;
};

}  // namespace travel::ui
