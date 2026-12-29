// src/ui/aigc_studio_widget.h
// 独立 AI 视频创作工坊（支持上传拍摄照片 + 自定义文字描述 -> AI 生成视频 -> 内置在线预览 -> 本地保存）
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <string>
#include <vector>

#ifdef HAVE_QT_MULTIMEDIA
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QVideoWidget>
#endif

#include "aigc/aigc_animator.h"
#include "common/diary_types.h"

namespace travel::ui {

class AigcStudioWidget : public QWidget {
    Q_OBJECT

public:
    using DiaryProvider = std::function<std::vector<DiaryEntry>()>;

    explicit AigcStudioWidget(QWidget* parent = nullptr);
    ~AigcStudioWidget() override;

    void setDiaryProvider(DiaryProvider provider);
    void syncConfigFromSaved();
    void refreshDiaryOptions();
    void runDemo();
    void loadFromDiaryAndGenerate(const DiaryEntry& diary);
    void stopPlayback();

protected:
    bool eventFilter(QObject* obj, QEvent* event) override;

private slots:
    void onAddPhotos();
    void onRemoveSelectedPhoto();
    void onMovePhotoUp();
    void onMovePhotoDown();
    void onClearPhotos();
    void onImportFromDiary();
    void onGenerate();
    void onTogglePlay();
    void onSaveLocal();
    void onOpenFolder();
    void onToggleStoryboard();
    void onToggleSettingsDrawer();
    void onPullModels();
    void onSaveConfig();
    void onTick();
    void onSeekSliderMoved(int value);
    void onToggleMute();

private:
    void setupUi();
    QWidget* createHeaderBar();
    QWidget* createSettingsDrawer();
    QWidget* createCreationPanel();
    QWidget* createPreviewPanel();
    void addPhotoFiles(const QStringList& paths);
    void refreshPhotoStrip();
    void refreshStyleButtons();
    void refreshModelsForProvider(AigcProvider prov);
    void runSmartDetect();
    void updateStatusBadge(const QString& text, bool okTone);
    void updateTimeReadout(qint64 currentMs, qint64 totalMs);
    void renderCurrent2dFrame();
    void showEmptyCanvasHint();
    QString selectedStyleText() const;
    void setSelectedStyle(const QString& style);
    QString currentOutputLabel() const;

    DiaryProvider diaryProvider_;

    // 顶部栏与折叠设置抽屉
    QLabel* detectBadge_ = nullptr;
    QComboBox* providerCombo_ = nullptr;
    QComboBox* modelCombo_ = nullptr;
    QPushButton* pullModelsBtn_ = nullptr;
    QPushButton* settingsToggleBtn_ = nullptr;

    QFrame* settingsDrawer_ = nullptr;
    QLineEdit* baseUrlInput_ = nullptr;
    QLineEdit* apiKeyInput_ = nullptr;
    QCheckBox* showKeyCheck_ = nullptr;
    QLabel* settingsHintLabel_ = nullptr;
    QPushButton* saveCfgBtn_ = nullptr;

    // 左侧创作区（完全解耦于游记）
    QLabel* photoCountBadge_ = nullptr;
    QFrame* dropZone_ = nullptr;
    QListWidget* photoStrip_ = nullptr;
    QWidget* photoActionsRow_ = nullptr;
    QPlainTextEdit* descriptionEdit_ = nullptr;
    QLineEdit* locationInput_ = nullptr;
    QList<QPushButton*> styleButtons_;
    int activeStyleIndex_ = 0;
    QPushButton* generateBtn_ = nullptr;
    QProgressBar* progressBar_ = nullptr;
    QStringList uploadedPhotos_;

    // 右侧影院预览与导出区
    QStackedWidget* playerStack_ = nullptr;
    QLabel* canvasLabel_ = nullptr;
#ifdef HAVE_QT_MULTIMEDIA
    QVideoWidget* videoWidget_ = nullptr;
    QMediaPlayer* mediaPlayer_ = nullptr;
    QAudioOutput* audioOutput_ = nullptr;
#endif
    QPushButton* playPauseBtn_ = nullptr;
    QSlider* seekSlider_ = nullptr;
    QLabel* timeLabel_ = nullptr;
    QPushButton* muteBtn_ = nullptr;

    QLabel* statusLabel_ = nullptr;
    QPushButton* saveLocalBtn_ = nullptr;
    QPushButton* openFolderBtn_ = nullptr;
    QPushButton* storyboardToggleBtn_ = nullptr;
    QListWidget* storyboardList_ = nullptr;

    // 播放状态
    QTimer* animTimer_ = nullptr;
    AigcAnimationResult currentAnim_;
    std::string currentLabel_;
    std::string currentStyle_;
    QString lastSavedFilePath_;
    int animFrameIdx_ = 0;
    double animFrameProgress_ = 0.0;
    bool animPlaying_ = false;
    bool sliderDragging_ = false;
    bool muted_ = false;
};

}  // namespace travel::ui
