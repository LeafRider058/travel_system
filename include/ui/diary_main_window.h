#pragma once

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextEdit>
#include <QTimer>
#include <string>
#include <vector>

#include "aigc/aigc_animator.h"
#include "services/diary_service.h"

namespace travel::ui {

class DiaryMainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit DiaryMainWindow(QWidget* parent = nullptr);
    ~DiaryMainWindow() override;
    void runAigcDemo();  // 自动切换到 AIGC 页并生成真实 AI 旅游动画（用于演示与截图验收）
    void syncAigcConfigFromSaved();  // 自动同步本地保存的大模型配置并智能识别 AIGC 引擎

private slots:
    void onRefreshRecommend();
    void onSearchDestination();
    void onExactTitleSearch();
    void onFullTextSearch();
    void onDiarySelected(int row, int col);
    void onSubmitRating();

    void onAddImage();
    void onAddVideo();
    void onPreviewCompression();
    void onPublishDiary();

    void onGenerateAigc();
    void onTogglePlayAigc();
    void onExportAigc();
    void onAigcTick();

    void onRunBenchmarks();

private:
    void setupUi();
    QWidget* createCommunityTab();
    QWidget* createWriteTab();
    QWidget* createAigcTab();
    QWidget* createBenchmarkTab();

    void populateDiaryTable(const std::vector<DiaryEntry>& entries);
    void showDiaryDetail(const DiaryEntry& entry);
    void refreshAigcDiarySelector();
    void saveRepository();

    services::DiaryService diaryService_;
    std::string storagePath_;
    std::vector<DiaryEntry> currentDisplayed_;
    int selectedDiaryId_ = -1;

    // 顶部用户栏
    QComboBox* userCombo_ = nullptr;
    QLineEdit* interestInput_ = nullptr;
    QLabel* statusBadge_ = nullptr;

    // Tab 1: 日记社区与检索
    QComboBox* sortModeCombo_ = nullptr;
    QSpinBox* topKSpin_ = nullptr;
    QLineEdit* destSearchInput_ = nullptr;
    QLineEdit* exactTitleInput_ = nullptr;
    QComboBox* exactAlgoCombo_ = nullptr;
    QLineEdit* fullTextInput_ = nullptr;
    QComboBox* fullTextAlgoCombo_ = nullptr;
    QLabel* searchStatsLabel_ = nullptr;
    QTableWidget* diaryTable_ = nullptr;
    QTextBrowser* detailBrowser_ = nullptr;
    QLineEdit* commentInput_ = nullptr;
    QDoubleSpinBox* rateSpin_ = nullptr;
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

    // Tab 3: AIGC 旅游动画
    QComboBox* aigcDiaryCombo_ = nullptr;
    QComboBox* aigcProviderCombo_ = nullptr;
    QComboBox* aigcModelCombo_ = nullptr;
    QComboBox* aigcStyleCombo_ = nullptr;
    QLineEdit* aigcBaseUrlInput_ = nullptr;
    QLineEdit* aigcApiKeyInput_ = nullptr;
    QLabel* aigcDetectBadge_ = nullptr;
    QPushButton* aigcPullModelsBtn_ = nullptr;
    QProgressBar* aigcProgressBar_ = nullptr;
    QLabel* aigcCanvasLabel_ = nullptr;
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
};

}  // namespace travel::ui
