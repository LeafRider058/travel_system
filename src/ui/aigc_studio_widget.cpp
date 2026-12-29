// src/ui/aigc_studio_widget.cpp
#include "aigc_studio_widget.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "aigc/llm_client.h"
#include "app_theme.h"
#include "motion.h"
#include "theme.h"

namespace travel::ui {

namespace {

const char* kStyleOptions[4] = {
    "电影胶片写实风",
    "新海诚/宫崎骏动画风",
    "中国水墨丹青风",
    "赛博朋克光影风",
};

const char* kStyleShortLabels[4] = {
    "电影写实",
    "日系动漫",
    "水墨国风",
    "赛博霓虹",
};

bool isSupportedImagePath(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("png") || ext == QLatin1String("jpg") ||
           ext == QLatin1String("jpeg") || ext == QLatin1String("webp") ||
           ext == QLatin1String("bmp");
}

QIcon buildRoundedThumb(const QString& path, const QSize& sz) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage img = reader.read();
    if (img.isNull()) return QIcon();
    QImage scaled = img.scaled(sz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (scaled.width() > sz.width() || scaled.height() > sz.height()) {
        scaled = scaled.copy((scaled.width() - sz.width()) / 2,
                             (scaled.height() - sz.height()) / 2,
                             sz.width(), sz.height());
    }
    QPixmap out(sz);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, sz.width(), sz.height()), 7.0, 7.0);
    p.setClipPath(clip);
    p.drawImage(0, 0, scaled);
    p.end();
    return QIcon(out);
}

QString formatMs(qint64 ms) {
    const qint64 totalSec = std::max<qint64>(0, ms / 1000);
    const qint64 m = totalSec / 60;
    const qint64 s = totalSec % 60;
    return QStringLiteral("%1:%2").arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
}

constexpr int k2dSceneMs = 3800;

}  // namespace

AigcStudioWidget::AigcStudioWidget(QWidget* parent) : QWidget(parent) {
    setupUi();
    refreshModelsForProvider(AigcProvider::PollinationsFreeAI);
    syncConfigFromSaved();
    refreshPhotoStrip();
    refreshStyleButtons();
    showEmptyCanvasHint();
}

AigcStudioWidget::~AigcStudioWidget() {
    stopPlayback();
}

void AigcStudioWidget::stopPlayback() {
    if (animTimer_) animTimer_->stop();
    animPlaying_ = false;
#ifdef HAVE_QT_MULTIMEDIA
    if (mediaPlayer_) {
        mediaPlayer_->stop();
        mediaPlayer_->setSource(QUrl());
    }
#endif
}

void AigcStudioWidget::setDiaryProvider(DiaryProvider provider) {
    diaryProvider_ = std::move(provider);
}

void AigcStudioWidget::refreshDiaryOptions() {
    // 独立创作工坊默认不绑定游记；仅在用户主动点击「从日记导入」时按需拉取
}

void AigcStudioWidget::setupUi() {
    setObjectName(QStringLiteral("AigcStudioRoot"));
    ThemeManager::instance().setSheet(
        this, QStringLiteral("QWidget#AigcStudioRoot { background:#f4f7fb; }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    root->addWidget(createHeaderBar());
    root->addWidget(createSettingsDrawer());

    auto* body = new QHBoxLayout();
    body->setContentsMargins(16, 14, 16, 14);
    body->setSpacing(16);

    body->addWidget(createCreationPanel());
    body->addWidget(createPreviewPanel(), 1);
    root->addLayout(body, 1);

    animTimer_ = new QTimer(this);
    animTimer_->setInterval(33);
    connect(animTimer_, &QTimer::timeout, this, &AigcStudioWidget::onTick);
}

QWidget* AigcStudioWidget::createHeaderBar() {
    auto* bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("AigcHeaderBar"));
    bar->setFixedHeight(52);
    ThemeManager::instance().setSheet(
        bar, QStringLiteral("QFrame#AigcHeaderBar { background:#ffffff; border-bottom:1px solid #e2e8f0; }"));

    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(16, 6, 16, 6);
    row->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("AI 视频创作工坊"), bar);
    ThemeManager::instance().setSheet(
        title, QStringLiteral("QLabel { font-size:15px; font-weight:800; color:#0f172a; background:transparent; }"));
    row->addWidget(title);

    detectBadge_ = new QLabel(QStringLiteral("✦ 免 Key 2.5D 就绪"), bar);
    updateStatusBadge(QStringLiteral("✦ 免 Key 2.5D 就绪"), false);
    row->addWidget(detectBadge_);

    row->addStretch(1);

    providerCombo_ = new QComboBox(bar);
    for (int p = 0; p <= static_cast<int>(AigcProvider::WorkBuddyLocal); ++p) {
        const auto prov = static_cast<AigcProvider>(p);
        providerCombo_->addItem(aigc::LlmClient::aigcProviderDisplayName(prov), p);
    }
    providerCombo_->setMinimumWidth(220);
    providerCombo_->setMaximumWidth(280);
    providerCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    row->addWidget(providerCombo_);

    modelCombo_ = new QComboBox(bar);
    modelCombo_->setEditable(true);
    modelCombo_->setMinimumWidth(190);
    modelCombo_->setMaximumWidth(260);
    if (modelCombo_->lineEdit()) modelCombo_->lineEdit()->setCursorPosition(0);
    row->addWidget(modelCombo_);

    pullModelsBtn_ = new QPushButton(QStringLiteral("拉取模型"), bar);
    pullModelsBtn_->setProperty("role", QStringLiteral("accent"));
    pullModelsBtn_->setCursor(Qt::PointingHandCursor);
    pullModelsBtn_->setFixedHeight(32);
    row->addWidget(pullModelsBtn_);

    settingsToggleBtn_ = new QPushButton(QStringLiteral("⚙ 设置"), bar);
    settingsToggleBtn_->setProperty("role", QStringLiteral("secondary"));
    settingsToggleBtn_->setCursor(Qt::PointingHandCursor);
    settingsToggleBtn_->setFixedHeight(32);
    row->addWidget(settingsToggleBtn_);

    connect(providerCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        const auto prov = static_cast<AigcProvider>(providerCombo_->currentData().toInt());
        refreshModelsForProvider(prov);
    });
    connect(providerCombo_, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const auto prov = static_cast<AigcProvider>(providerCombo_->currentData().toInt());
        if (prov == AigcProvider::WorkBuddyLocal && pullModelsBtn_->isEnabled()) {
            QTimer::singleShot(0, this, &AigcStudioWidget::onPullModels);
        }
    });
    connect(pullModelsBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onPullModels);
    connect(settingsToggleBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onToggleSettingsDrawer);

    return bar;
}

QWidget* AigcStudioWidget::createSettingsDrawer() {
    settingsDrawer_ = new QFrame(this);
    settingsDrawer_->setObjectName(QStringLiteral("AigcSettingsDrawer"));
    ThemeManager::instance().setSheet(
        settingsDrawer_,
        QStringLiteral("QFrame#AigcSettingsDrawer { background:#f8fbff; border-bottom:1px solid #dbeafe; }"));

    auto* vbox = new QVBoxLayout(settingsDrawer_);
    vbox->setContentsMargins(16, 10, 16, 10);
    vbox->setSpacing(8);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(6);

    auto* urlLbl = new QLabel(QStringLiteral("接口地址"), settingsDrawer_);
    urlLbl->setStyleSheet(QStringLiteral("color:#475569; font-size:12px; font-weight:600;"));
    baseUrlInput_ = new QLineEdit(settingsDrawer_);
    baseUrlInput_->setPlaceholderText(QStringLiteral("留空使用官方默认地址；粘贴中转 Base URL 自动识别"));

    auto* keyLbl = new QLabel(QStringLiteral("API Key"), settingsDrawer_);
    keyLbl->setStyleSheet(QStringLiteral("color:#475569; font-size:12px; font-weight:600;"));
    apiKeyInput_ = new QLineEdit(settingsDrawer_);
    apiKeyInput_->setEchoMode(QLineEdit::Password);
    apiKeyInput_->setPlaceholderText(QStringLiteral("WorkBuddy / 免 Key 模式留空；支持智谱/通义万相/硅基流动/豆包/Gemini"));

    showKeyCheck_ = new QCheckBox(QStringLiteral("显示"), settingsDrawer_);
    connect(showKeyCheck_, &QCheckBox::toggled, this, [this](bool on) {
        apiKeyInput_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });

    grid->addWidget(urlLbl, 0, 0);
    grid->addWidget(baseUrlInput_, 0, 1);
    grid->addWidget(keyLbl, 0, 2);
    grid->addWidget(apiKeyInput_, 0, 3);
    grid->addWidget(showKeyCheck_, 0, 4);
    grid->setColumnStretch(1, 2);
    grid->setColumnStretch(3, 3);
    vbox->addLayout(grid);

    auto* row2 = new QHBoxLayout();
    settingsHintLabel_ = new QLabel(
        QStringLiteral("粘贴 API Key 或自定义代理地址后自动匹配引擎；保存后与 AI 对话共用本机配置。"),
        settingsDrawer_);
    settingsHintLabel_->setStyleSheet(QStringLiteral("color:#64748b; font-size:11.5px;"));
    row2->addWidget(settingsHintLabel_, 1);

    saveCfgBtn_ = new QPushButton(QStringLiteral("保存配置"), settingsDrawer_);
    saveCfgBtn_->setProperty("role", QStringLiteral("accent"));
    saveCfgBtn_->setCursor(Qt::PointingHandCursor);
    saveCfgBtn_->setFixedHeight(28);
    connect(saveCfgBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onSaveConfig);
    row2->addWidget(saveCfgBtn_);
    vbox->addLayout(row2);

    connect(apiKeyInput_, &QLineEdit::textChanged, this, &AigcStudioWidget::runSmartDetect);
    connect(baseUrlInput_, &QLineEdit::editingFinished, this, &AigcStudioWidget::runSmartDetect);

    settingsDrawer_->setVisible(false);
    return settingsDrawer_;
}

QWidget* AigcStudioWidget::createCreationPanel() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(372);
    ThemeManager::instance().setSheet(
        scroll, QStringLiteral("QScrollArea { background:transparent; border:none; }"));

    auto* host = new QWidget(scroll);
    host->setStyleSheet(QStringLiteral("background:transparent;"));
    auto* col = new QVBoxLayout(host);
    col->setContentsMargins(0, 0, 4, 0);
    col->setSpacing(12);

    const QString cardQss = QStringLiteral(
        "QFrame[studioCard=\"true\"] { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }");

    // ---- 卡片 1：拍摄照片（独立上传，支持拖拽） ----
    auto* photoCard = new QFrame(host);
    photoCard->setProperty("studioCard", true);
    ThemeManager::instance().setSheet(photoCard, cardQss);
    auto* photoLay = new QVBoxLayout(photoCard);
    photoLay->setContentsMargins(14, 12, 14, 12);
    photoLay->setSpacing(8);

    auto* pHead = new QHBoxLayout();
    auto* pTitle = new QLabel(QStringLiteral("拍摄照片"), photoCard);
    pTitle->setStyleSheet(QStringLiteral("font-size:13px; font-weight:700; color:#0f172a; background:transparent;"));
    pHead->addWidget(pTitle);

    photoCountBadge_ = new QLabel(QStringLiteral("0 张"), photoCard);
    photoCountBadge_->setStyleSheet(QStringLiteral(
        "background:#eff6ff; color:#1d4ed8; padding:2px 8px; border-radius:9px; font-size:11px; font-weight:700;"));
    pHead->addWidget(photoCountBadge_);
    pHead->addStretch(1);

    auto* importBtn = new QPushButton(QStringLiteral("从日记导入"), photoCard);
    importBtn->setCursor(Qt::PointingHandCursor);
    importBtn->setFlat(true);
    importBtn->setStyleSheet(QStringLiteral(
        "QPushButton { color:#2563eb; font-size:11.5px; font-weight:600; border:none; background:transparent; padding:2px 4px; }"
        "QPushButton:hover { color:#1d4ed8; text-decoration:underline; }"));
    connect(importBtn, &QPushButton::clicked, this, &AigcStudioWidget::onImportFromDiary);
    pHead->addWidget(importBtn);

    auto* clearBtn = new QPushButton(QStringLiteral("清空"), photoCard);
    clearBtn->setCursor(Qt::PointingHandCursor);
    clearBtn->setFlat(true);
    clearBtn->setStyleSheet(QStringLiteral(
        "QPushButton { color:#64748b; font-size:11.5px; border:none; background:transparent; padding:2px 4px; }"
        "QPushButton:hover { color:#dc2626; }"));
    connect(clearBtn, &QPushButton::clicked, this, &AigcStudioWidget::onClearPhotos);
    pHead->addWidget(clearBtn);
    photoLay->addLayout(pHead);

    dropZone_ = new QFrame(photoCard);
    dropZone_->setObjectName(QStringLiteral("AigcDropZone"));
    dropZone_->setAcceptDrops(true);
    dropZone_->setCursor(Qt::PointingHandCursor);
    dropZone_->setFixedHeight(74);
    dropZone_->installEventFilter(this);
    ThemeManager::instance().setSheet(
        dropZone_,
        QStringLiteral(
            "QFrame#AigcDropZone { background:#f8fafc; border:1.5px dashed #cbd5e1; border-radius:10px; }"
            "QFrame#AigcDropZone:hover { background:#eff6ff; border-color:#60a5fa; }"));
    auto* dzLay = new QVBoxLayout(dropZone_);
    dzLay->setContentsMargins(10, 8, 10, 8);
    dzLay->setSpacing(2);
    dzLay->setAlignment(Qt::AlignCenter);

    auto* dzMain = new QLabel(QStringLiteral("+ 点击上传或拖拽拍摄照片到这里"), dropZone_);
    dzMain->setAlignment(Qt::AlignCenter);
    dzMain->setAttribute(Qt::WA_TransparentForMouseEvents);
    dzMain->setStyleSheet(QStringLiteral("color:#1e293b; font-size:12.5px; font-weight:700; background:transparent;"));
    auto* dzSub = new QLabel(QStringLiteral("支持多选 JPG / PNG / WebP / BMP，无需关联游记"), dropZone_);
    dzSub->setAlignment(Qt::AlignCenter);
    dzSub->setAttribute(Qt::WA_TransparentForMouseEvents);
    dzSub->setStyleSheet(QStringLiteral("color:#64748b; font-size:11px; background:transparent;"));
    dzLay->addWidget(dzMain);
    dzLay->addWidget(dzSub);
    photoLay->addWidget(dropZone_);

    photoStrip_ = new QListWidget(photoCard);
    photoStrip_->setViewMode(QListView::IconMode);
    photoStrip_->setFlow(QListView::LeftToRight);
    photoStrip_->setWrapping(false);
    photoStrip_->setIconSize(QSize(78, 56));
    photoStrip_->setGridSize(QSize(88, 68));
    photoStrip_->setFixedHeight(80);
    photoStrip_->setResizeMode(QListView::Adjust);
    photoStrip_->setMovement(QListView::Static);
    photoStrip_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    photoStrip_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    ThemeManager::instance().setSheet(
        photoStrip_,
        QStringLiteral(
            "QListWidget { background:transparent; border:none; outline:none; }"
            "QListWidget::item { border:1.5px solid transparent; border-radius:8px; padding:2px; }"
            "QListWidget::item:selected { border-color:#2563eb; background:#eff6ff; }"));
    photoStrip_->setVisible(false);
    photoLay->addWidget(photoStrip_);

    photoActionsRow_ = new QWidget(photoCard);
    auto* paLay = new QHBoxLayout(photoActionsRow_);
    paLay->setContentsMargins(0, 0, 0, 0);
    paLay->setSpacing(6);
    auto mkMiniBtn = [&](const QString& text, auto slot) {
        auto* b = new QPushButton(text, photoActionsRow_);
        b->setCursor(Qt::PointingHandCursor);
        b->setFixedHeight(24);
        b->setStyleSheet(QStringLiteral(
            "QPushButton { background:#f1f5f9; color:#334155; border:1px solid #e2e8f0;"
            "border-radius:6px; font-size:11px; padding:0 8px; }"
            "QPushButton:hover { background:#e2e8f0; }"));
        connect(b, &QPushButton::clicked, this, slot);
        return b;
    };
    paLay->addWidget(mkMiniBtn(QStringLiteral("左移"), &AigcStudioWidget::onMovePhotoUp));
    paLay->addWidget(mkMiniBtn(QStringLiteral("右移"), &AigcStudioWidget::onMovePhotoDown));
    paLay->addStretch(1);
    paLay->addWidget(mkMiniBtn(QStringLiteral("移除选中"), &AigcStudioWidget::onRemoveSelectedPhoto));
    photoActionsRow_->setVisible(false);
    photoLay->addWidget(photoActionsRow_);

    col->addWidget(photoCard);

    // ---- 卡片 2：文字描述与画面要求 ----
    auto* textCard = new QFrame(host);
    textCard->setProperty("studioCard", true);
    ThemeManager::instance().setSheet(textCard, cardQss);
    auto* textLay = new QVBoxLayout(textCard);
    textLay->setContentsMargins(14, 12, 14, 12);
    textLay->setSpacing(8);

    auto* tTitle = new QLabel(QStringLiteral("画面描述"), textCard);
    tTitle->setStyleSheet(QStringLiteral("font-size:13px; font-weight:700; color:#0f172a; background:transparent;"));
    textLay->addWidget(tTitle);

    descriptionEdit_ = new QPlainTextEdit(textCard);
    descriptionEdit_->setMinimumHeight(112);
    descriptionEdit_->setMaximumHeight(160);
    descriptionEdit_->setPlaceholderText(
        QStringLiteral("描述你想生成的视频画面、旅途故事、镜头运动或氛围旁白……\n"
                       "例如：清晨薄雾中镜头缓缓拉远，阳光穿过古老石桥洒在湖面上，结尾转为晚霞倒影。"));
    ThemeManager::instance().setSheet(
        descriptionEdit_,
        QStringLiteral(
            "QPlainTextEdit { background:#f8fafc; border:1px solid #cbd5e1; border-radius:8px;"
            "padding:8px; font-size:12.5px; color:#0f172a; }"
            "QPlainTextEdit:focus { border-color:#2563eb; background:#ffffff; }"));
    textLay->addWidget(descriptionEdit_);

    locationInput_ = new QLineEdit(textCard);
    locationInput_->setPlaceholderText(QStringLiteral("主题 / 地点（选填，用于字幕与天气光影，如：西湖、故宫、雪山）"));
    locationInput_->setFixedHeight(32);
    textLay->addWidget(locationInput_);

    col->addWidget(textCard);

    // ---- 卡片 3：视觉画风（2×2 轻量胶囊） ----
    auto* styleCard = new QFrame(host);
    styleCard->setProperty("studioCard", true);
    ThemeManager::instance().setSheet(styleCard, cardQss);
    auto* styleLay = new QVBoxLayout(styleCard);
    styleLay->setContentsMargins(14, 12, 14, 12);
    styleLay->setSpacing(8);

    auto* sTitle = new QLabel(QStringLiteral("视觉风格"), styleCard);
    sTitle->setStyleSheet(QStringLiteral("font-size:13px; font-weight:700; color:#0f172a; background:transparent;"));
    styleLay->addWidget(sTitle);

    auto* sGrid = new QGridLayout();
    sGrid->setHorizontalSpacing(8);
    sGrid->setVerticalSpacing(8);
    styleButtons_.clear();
    for (int i = 0; i < 4; ++i) {
        auto* btn = new QPushButton(QString::fromUtf8(kStyleShortLabels[i]), styleCard);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(34);
        btn->setToolTip(QString::fromUtf8(kStyleOptions[i]));
        connect(btn, &QPushButton::clicked, this, [this, i]() {
            activeStyleIndex_ = i;
            refreshStyleButtons();
        });
        sGrid->addWidget(btn, i / 2, i % 2);
        styleButtons_.append(btn);
    }
    styleLay->addLayout(sGrid);
    col->addWidget(styleCard);

    // ---- 主操作按钮 + 进度条 ----
    generateBtn_ = new QPushButton(QStringLiteral("生成 AI 视频"), host);
    generateBtn_->setCursor(Qt::PointingHandCursor);
    generateBtn_->setFixedHeight(42);
    generateBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #2563eb, stop:1 #0284c7);"
        "color:#ffffff; border:none; border-radius:10px; font-size:14px; font-weight:800; }"
        "QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #3b82f6, stop:1 #0ea5e9); }"
        "QPushButton:disabled { background:#cbd5e1; color:#64748b; }"));
    connect(generateBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onGenerate);
    col->addWidget(generateBtn_);

    progressBar_ = new QProgressBar(host);
    progressBar_->setTextVisible(false);
    progressBar_->setFixedHeight(6);
    progressBar_->setRange(0, 4);
    progressBar_->setValue(0);
    progressBar_->setStyleSheet(QStringLiteral(
        "QProgressBar { background:#e2e8f0; border:none; border-radius:3px; }"
        "QProgressBar::chunk { background:#2563eb; border-radius:3px; }"));
    progressBar_->setVisible(false);
    col->addWidget(progressBar_);

    col->addStretch(1);
    scroll->setWidget(host);
    return scroll;
}

QWidget* AigcStudioWidget::createPreviewPanel() {
    auto* wrap = new QWidget(this);
    auto* col = new QVBoxLayout(wrap);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(10);

    // ---- 影院播放舞台 + 控制条 ----
    auto* theater = new QFrame(wrap);
    theater->setObjectName(QStringLiteral("AigcTheater"));
    theater->setStyleSheet(QStringLiteral(
        "QFrame#AigcTheater { background:#060a14; border:1px solid #1e293b; border-radius:14px; }"));
    auto* thLay = new QVBoxLayout(theater);
    thLay->setContentsMargins(0, 0, 0, 0);
    thLay->setSpacing(0);

    playerStack_ = new QStackedWidget(theater);
    playerStack_->setMinimumSize(500, 310);
    playerStack_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    canvasLabel_ = new QLabel(playerStack_);
    canvasLabel_->setAlignment(Qt::AlignCenter);
    canvasLabel_->setWordWrap(true);
    canvasLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    canvasLabel_->setStyleSheet(QStringLiteral(
        "background:#060a14; color:#94a3b8; font-size:13px; border:none; padding:0px;"));
    playerStack_->addWidget(canvasLabel_);

#ifdef HAVE_QT_MULTIMEDIA
    videoWidget_ = new QVideoWidget(playerStack_);
    videoWidget_->setStyleSheet(QStringLiteral("background:#060a14;"));
    playerStack_->addWidget(videoWidget_);

    mediaPlayer_ = new QMediaPlayer(this);
    audioOutput_ = new QAudioOutput(this);
    audioOutput_->setVolume(0.75f);
    mediaPlayer_->setAudioOutput(audioOutput_);
    mediaPlayer_->setVideoOutput(videoWidget_);
    mediaPlayer_->setLoops(QMediaPlayer::Infinite);

    connect(mediaPlayer_, &QMediaPlayer::positionChanged, this, [this](qint64 pos) {
        if (sliderDragging_ || !currentAnim_.hasRealVideo) return;
        const qint64 dur = mediaPlayer_->duration();
        if (dur > 0) {
            const QSignalBlocker b(seekSlider_);
            seekSlider_->setValue(static_cast<int>(std::clamp<qint64>(pos * 1000 / dur, 0, 1000)));
        }
        updateTimeReadout(pos, dur);
    });
    connect(mediaPlayer_, &QMediaPlayer::durationChanged, this, [this](qint64 dur) {
        if (currentAnim_.hasRealVideo) {
            updateTimeReadout(mediaPlayer_->position(), dur);
        }
    });
#endif

    thLay->addWidget(playerStack_, 1);

    // 底部极简播控条
    auto* transport = new QFrame(theater);
    transport->setFixedHeight(44);
    transport->setStyleSheet(QStringLiteral(
        "QFrame { background:#0b1220; border-top:1px solid #1e293b;"
        "border-bottom-left-radius:14px; border-bottom-right-radius:14px; }"));
    auto* tRow = new QHBoxLayout(transport);
    tRow->setContentsMargins(12, 6, 14, 6);
    tRow->setSpacing(10);

    playPauseBtn_ = new QPushButton(QStringLiteral("播放"), transport);
    playPauseBtn_->setEnabled(false);
    playPauseBtn_->setCursor(Qt::PointingHandCursor);
    playPauseBtn_->setFixedSize(64, 28);
    playPauseBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:#1e293b; color:#f1f5f9; border:none; border-radius:7px;"
        "font-size:12px; font-weight:700; }"
        "QPushButton:hover { background:#334155; }"
        "QPushButton:disabled { color:#475569; background:#0f172a; }"));
    connect(playPauseBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onTogglePlay);
    tRow->addWidget(playPauseBtn_);

    seekSlider_ = new QSlider(Qt::Horizontal, transport);
    seekSlider_->setRange(0, 1000);
    seekSlider_->setValue(0);
    seekSlider_->setEnabled(false);
    seekSlider_->setStyleSheet(QStringLiteral(
        "QSlider::groove:horizontal { height:4px; background:#334155; border-radius:2px; }"
        "QSlider::sub-page:horizontal { background:#38bdf8; border-radius:2px; }"
        "QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0;"
        "background:#f8fafc; border-radius:6px; }"));
    connect(seekSlider_, &QSlider::sliderPressed, this, [this]() { sliderDragging_ = true; });
    connect(seekSlider_, &QSlider::sliderReleased, this, [this]() {
        sliderDragging_ = false;
        onSeekSliderMoved(seekSlider_->value());
    });
    connect(seekSlider_, &QSlider::sliderMoved, this, &AigcStudioWidget::onSeekSliderMoved);
    tRow->addWidget(seekSlider_, 1);

    timeLabel_ = new QLabel(QStringLiteral("00:00 / 00:00"), transport);
    timeLabel_->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:11.5px; font-family:Consolas,monospace;"));
    tRow->addWidget(timeLabel_);

    muteBtn_ = new QPushButton(QStringLiteral("静音"), transport);
    muteBtn_->setCursor(Qt::PointingHandCursor);
    muteBtn_->setFixedSize(48, 26);
    muteBtn_->setVisible(false);
    muteBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:transparent; color:#94a3b8; border:1px solid #334155;"
        "border-radius:6px; font-size:11px; }"
        "QPushButton:hover { color:#f8fafc; border-color:#64748b; }"));
    connect(muteBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onToggleMute);
    tRow->addWidget(muteBtn_);

    thLay->addWidget(transport);
    col->addWidget(theater, 1);

    // ---- 导出与分镜工具栏 ----
    auto* actionCard = new QFrame(wrap);
    actionCard->setObjectName(QStringLiteral("AigcActionBar"));
    ThemeManager::instance().setSheet(
        actionCard,
        QStringLiteral("QFrame#AigcActionBar { background:#ffffff; border:1px solid #e2e8f0; border-radius:12px; }"));
    auto* aRow = new QHBoxLayout(actionCard);
    aRow->setContentsMargins(14, 10, 14, 10);
    aRow->setSpacing(10);

    statusLabel_ = new QLabel(
        QStringLiteral("上传照片并填写描述后，点击左侧「生成 AI 视频」开始创作。"), actionCard);
    statusLabel_->setWordWrap(true);
    statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    statusLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:12px; background:transparent;"));
    aRow->addWidget(statusLabel_, 1);

    storyboardToggleBtn_ = new QPushButton(QStringLiteral("分镜脚本"), actionCard);
    storyboardToggleBtn_->setProperty("role", QStringLiteral("secondary"));
    storyboardToggleBtn_->setCursor(Qt::PointingHandCursor);
    storyboardToggleBtn_->setFixedHeight(32);
    storyboardToggleBtn_->setEnabled(false);
    connect(storyboardToggleBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onToggleStoryboard);
    aRow->addWidget(storyboardToggleBtn_);

    openFolderBtn_ = new QPushButton(QStringLiteral("打开目录"), actionCard);
    openFolderBtn_->setProperty("role", QStringLiteral("secondary"));
    openFolderBtn_->setCursor(Qt::PointingHandCursor);
    openFolderBtn_->setFixedHeight(32);
    openFolderBtn_->setVisible(false);
    connect(openFolderBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onOpenFolder);
    aRow->addWidget(openFolderBtn_);

    saveLocalBtn_ = new QPushButton(QStringLiteral("保存到本地"), actionCard);
    saveLocalBtn_->setProperty("role", QStringLiteral("accent"));
    saveLocalBtn_->setCursor(Qt::PointingHandCursor);
    saveLocalBtn_->setFixedHeight(32);
    saveLocalBtn_->setEnabled(false);
    connect(saveLocalBtn_, &QPushButton::clicked, this, &AigcStudioWidget::onSaveLocal);
    aRow->addWidget(saveLocalBtn_);

    col->addWidget(actionCard);

    // ---- 可折叠分镜脚本列表 ----
    storyboardList_ = new QListWidget(wrap);
    storyboardList_->setWordWrap(true);
    storyboardList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    storyboardList_->setMaximumHeight(168);
    storyboardList_->setSpacing(4);
    ThemeManager::instance().setSheet(
        storyboardList_,
        QStringLiteral(
            "QListWidget { background:#ffffff; border:1px solid #e2e8f0; border-radius:10px; padding:6px; }"
            "QListWidget::item { padding:6px 8px; border-radius:7px; color:#1e293b; }"
            "QListWidget::item:selected { background:#eff6ff; color:#1d4ed8; font-weight:600; }"));
    storyboardList_->setVisible(false);
    connect(storyboardList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < static_cast<int>(currentAnim_.frames.size()) && !currentAnim_.hasRealVideo) {
            animFrameIdx_ = row;
            animFrameProgress_ = 0.0;
            renderCurrent2dFrame();
        }
    });
    col->addWidget(storyboardList_);

    return wrap;
}

bool AigcStudioWidget::eventFilter(QObject* obj, QEvent* event) {
    if (obj == dropZone_) {
        if (event->type() == QEvent::MouseButtonRelease) {
            onAddPhotos();
            return true;
        }
        if (event->type() == QEvent::DragEnter) {
            auto* e = static_cast<QDragEnterEvent*>(event);
            if (e->mimeData() && e->mimeData()->hasUrls()) {
                for (const QUrl& u : e->mimeData()->urls()) {
                    if (u.isLocalFile() && isSupportedImagePath(u.toLocalFile())) {
                        e->acceptProposedAction();
                        return true;
                    }
                }
            }
        }
        if (event->type() == QEvent::Drop) {
            auto* e = static_cast<QDropEvent*>(event);
            QStringList files;
            if (e->mimeData() && e->mimeData()->hasUrls()) {
                for (const QUrl& u : e->mimeData()->urls()) {
                    if (u.isLocalFile() && isSupportedImagePath(u.toLocalFile())) {
                        files.append(u.toLocalFile());
                    }
                }
            }
            if (!files.isEmpty()) {
                addPhotoFiles(files);
                e->acceptProposedAction();
            }
            return true;
        }
    }
    return QWidget::eventFilter(obj, event);
}

void AigcStudioWidget::onAddPhotos() {
    const QStringList files = QFileDialog::getOpenFileNames(
        this,
        QStringLiteral("选择拍摄照片（支持多选）"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
        QStringLiteral("图片文件 (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (!files.isEmpty()) {
        addPhotoFiles(files);
    }
}

void AigcStudioWidget::addPhotoFiles(const QStringList& paths) {
    int added = 0;
    for (const QString& p : paths) {
        const QString abs = QFileInfo(p).absoluteFilePath();
        if (!abs.isEmpty() && QFile::exists(abs) && isSupportedImagePath(abs) &&
            !uploadedPhotos_.contains(abs)) {
            uploadedPhotos_.append(abs);
            ++added;
        }
    }
    if (added > 0) {
        refreshPhotoStrip();
    }
}

void AigcStudioWidget::refreshPhotoStrip() {
    const int prevRow = photoStrip_->currentRow();
    photoStrip_->clear();
    for (const QString& path : uploadedPhotos_) {
        auto* item = new QListWidgetItem();
        item->setIcon(buildRoundedThumb(path, QSize(78, 56)));
        item->setToolTip(QFileInfo(path).fileName() + QStringLiteral("\n") + path);
        item->setData(Qt::UserRole, path);
        photoStrip_->addItem(item);
    }
    const bool hasPhotos = !uploadedPhotos_.isEmpty();
    photoStrip_->setVisible(hasPhotos);
    photoActionsRow_->setVisible(hasPhotos);
    photoCountBadge_->setText(QStringLiteral("%1 张").arg(uploadedPhotos_.size()));
    if (hasPhotos) {
        const int targetRow = (prevRow >= 0 && prevRow < photoStrip_->count()) ? prevRow : 0;
        photoStrip_->setCurrentRow(targetRow);
    }
}

void AigcStudioWidget::onRemoveSelectedPhoto() {
    const int row = photoStrip_->currentRow();
    if (row < 0 || row >= uploadedPhotos_.size()) return;
    uploadedPhotos_.removeAt(row);
    refreshPhotoStrip();
}

void AigcStudioWidget::onMovePhotoUp() {
    const int row = photoStrip_->currentRow();
    if (row <= 0 || row >= uploadedPhotos_.size()) return;
    uploadedPhotos_.swapItemsAt(row, row - 1);
    refreshPhotoStrip();
    photoStrip_->setCurrentRow(row - 1);
}

void AigcStudioWidget::onMovePhotoDown() {
    const int row = photoStrip_->currentRow();
    if (row < 0 || row + 1 >= uploadedPhotos_.size()) return;
    uploadedPhotos_.swapItemsAt(row, row + 1);
    refreshPhotoStrip();
    photoStrip_->setCurrentRow(row + 1);
}

void AigcStudioWidget::onClearPhotos() {
    if (uploadedPhotos_.isEmpty()) return;
    uploadedPhotos_.clear();
    refreshPhotoStrip();
}

void AigcStudioWidget::onImportFromDiary() {
    if (!diaryProvider_) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前未连接游记数据源。"));
        return;
    }
    const auto diaries = diaryProvider_();
    if (diaries.empty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("暂无可导入的游记。"));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("从旅游日记导入素材"));
    dlg.resize(460, 320);
    auto* lay = new QVBoxLayout(&dlg);
    auto* hint = new QLabel(QStringLiteral("选择一篇游记，将其文字和照片填入创作区（导入后可自由修改）："), &dlg);
    hint->setWordWrap(true);
    lay->addWidget(hint);

    auto* list = new QListWidget(&dlg);
    for (const auto& d : diaries) {
        list->addItem(QStringLiteral("#%1 [%2] %3（%4 张图）")
                          .arg(d.id)
                          .arg(QString::fromStdString(d.destination))
                          .arg(QString::fromStdString(d.title))
                          .arg(d.imagePaths.size()));
    }
    list->setCurrentRow(0);
    lay->addWidget(list, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted) return;
    const int idx = list->currentRow();
    if (idx < 0 || idx >= static_cast<int>(diaries.size())) return;

    const auto& chosen = diaries[static_cast<size_t>(idx)];
    locationInput_->setText(QString::fromStdString(chosen.destination));
    descriptionEdit_->setPlainText(QString::fromStdString(chosen.content).left(500));
    QStringList photos;
    for (const auto& p : chosen.imagePaths) {
        photos.append(QString::fromStdString(p));
    }
    addPhotoFiles(photos);
    statusLabel_->setText(QStringLiteral("已导入「%1」的素材，可继续增删照片或修改描述。").arg(QString::fromStdString(chosen.title)));
}

void AigcStudioWidget::refreshStyleButtons() {
    for (int i = 0; i < styleButtons_.size(); ++i) {
        const bool active = (i == activeStyleIndex_);
        ThemeManager::instance().setSheet(
            styleButtons_[i],
            active ? QStringLiteral(
                         "QPushButton { background:#eff6ff; color:#1d4ed8; border:1.5px solid #2563eb;"
                         "border-radius:8px; font-size:12px; font-weight:700; }")
                   : QStringLiteral(
                         "QPushButton { background:#f8fafc; color:#334155; border:1px solid #cbd5e1;"
                         "border-radius:8px; font-size:12px; font-weight:600; }"
                         "QPushButton:hover { background:#f1f5f9; border-color:#93c5fd; }"));
    }
}

QString AigcStudioWidget::selectedStyleText() const {
    const int idx = std::clamp(activeStyleIndex_, 0, 3);
    return QString::fromUtf8(kStyleOptions[idx]);
}

void AigcStudioWidget::setSelectedStyle(const QString& style) {
    for (int i = 0; i < 4; ++i) {
        if (style == QString::fromUtf8(kStyleOptions[i])) {
            activeStyleIndex_ = i;
            refreshStyleButtons();
            return;
        }
    }
}

void AigcStudioWidget::refreshModelsForProvider(AigcProvider prov) {
    modelCombo_->clear();
    modelCombo_->addItems(aigc::LlmClient::presetAigcModels(prov));
    if (modelCombo_->lineEdit()) modelCombo_->lineEdit()->setCursorPosition(0);
    if (aigc::LlmClient::isOfficialDefaultBaseUrl(baseUrlInput_->text())) {
        const QSignalBlocker ub(baseUrlInput_);
        baseUrlInput_->clear();
    }
    baseUrlInput_->setPlaceholderText(
        QStringLiteral("留空默认 %1").arg(aigc::LlmClient::defaultAigcBaseUrl(prov)));
}

void AigcStudioWidget::runSmartDetect() {
    AigcProvider detected = AigcProvider::PollinationsFreeAI;
    QString reason;
    if (aigc::LlmClient::detectAigcProvider(apiKeyInput_->text(), baseUrlInput_->text(), &detected, &reason)) {
        const int idx = providerCombo_->findData(static_cast<int>(detected));
        if (idx >= 0 && providerCombo_->currentIndex() != idx) {
            const QSignalBlocker blocker(providerCombo_);
            providerCombo_->setCurrentIndex(idx);
            refreshModelsForProvider(detected);
        }
        const bool isFree = (detected == AigcProvider::PollinationsFreeAI);
        updateStatusBadge(QStringLiteral("✦ ") + reason, !isFree);
    }
}

void AigcStudioWidget::updateStatusBadge(const QString& text, bool okTone) {
    if (!detectBadge_) return;
    detectBadge_->setText(text);
    detectBadge_->setStyleSheet(
        okTone ? QStringLiteral("background:#ecfdf5; color:#047857; border:1px solid #6ee7b7;"
                                "padding:3px 10px; border-radius:10px; font-size:11px; font-weight:700;")
               : QStringLiteral("background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe;"
                                "padding:3px 10px; border-radius:10px; font-size:11px; font-weight:700;"));
}

void AigcStudioWidget::syncConfigFromSaved() {
    if (!providerCombo_ || !modelCombo_ || !apiKeyInput_ || !baseUrlInput_) return;
    const auto saved = aigc::AigcAnimator::loadDefaultConfig();
    if (saved.apiKey.empty() && saved.provider != AigcProvider::WorkBuddyLocal) return;

    const QSignalBlocker b1(providerCombo_);
    const QSignalBlocker b2(apiKeyInput_);
    const QSignalBlocker b3(baseUrlInput_);

    AigcProvider targetProv = saved.provider;
    QString reason;
    aigc::LlmClient::detectAigcProvider(QString::fromStdString(saved.apiKey),
                                        QString::fromStdString(saved.apiBaseUrl),
                                        &targetProv, &reason);

    const int idx = providerCombo_->findData(static_cast<int>(targetProv));
    if (idx >= 0) providerCombo_->setCurrentIndex(idx);

    modelCombo_->clear();
    const QStringList presets = aigc::LlmClient::presetAigcModels(targetProv);
    modelCombo_->addItems(presets);
    if (!saved.modelName.empty()) {
        const QString m = QString::fromStdString(saved.modelName).trimmed();
        if (targetProv == AigcProvider::WorkBuddyLocal) {
            if (modelCombo_->findText(m) < 0) modelCombo_->insertItem(0, m);
            modelCombo_->setCurrentText(m);
        } else if (presets.contains(m)) {
            modelCombo_->setCurrentText(m);
        }
    }

    apiKeyInput_->setText(QString::fromStdString(saved.apiKey));
    const QString savedUrl = QString::fromStdString(saved.apiBaseUrl).trimmed();
    if (!savedUrl.isEmpty() && !aigc::LlmClient::isOfficialDefaultBaseUrl(savedUrl)) {
        baseUrlInput_->setText(savedUrl);
    } else {
        baseUrlInput_->clear();
    }
    baseUrlInput_->setPlaceholderText(
        QStringLiteral("留空默认 %1").arg(aigc::LlmClient::defaultAigcBaseUrl(targetProv)));
    updateStatusBadge(QStringLiteral("✦ %1").arg(aigc::LlmClient::aigcProviderDisplayName(targetProv)), true);
}

void AigcStudioWidget::onToggleSettingsDrawer() {
    const bool open = settingsDrawer_->isHidden();
    motion::setExpanded(settingsDrawer_, open);
    settingsToggleBtn_->setText(open ? QStringLiteral("收起设置") : QStringLiteral("⚙ 设置"));
}

void AigcStudioWidget::onPullModels() {
    const auto prov = static_cast<AigcProvider>(providerCombo_->currentData().toInt());
    pullModelsBtn_->setEnabled(false);
    statusLabel_->setStyleSheet(QStringLiteral("color:#2563eb; font-size:12px; font-weight:600; background:transparent;"));
    statusLabel_->setText(prov == AigcProvider::WorkBuddyLocal
                              ? QStringLiteral("正在连接本机 WorkBuddy 并拉取可用模型...")
                              : QStringLiteral("正在测试接口并拉取可用模型..."));
    QCoreApplication::processEvents();

    const auto res = aigc::LlmClient::listAigcModels(prov, baseUrlInput_->text(), apiKeyInput_->text());
    pullModelsBtn_->setEnabled(true);
    if (!res.models.isEmpty()) {
        const QString prev = modelCombo_->currentText().trimmed();
        modelCombo_->clear();
        modelCombo_->addItems(res.models);
        if (!prev.isEmpty() && res.models.contains(prev)) modelCombo_->setCurrentText(prev);
    }
    if (res.ok) {
        statusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-size:12px; font-weight:600; background:transparent;"));
        statusLabel_->setText(QStringLiteral("已连通 · ") + res.message);
        if (prov == AigcProvider::WorkBuddyLocal) {
            updateStatusBadge(QStringLiteral("● WorkBuddy · %1 模型").arg(res.models.size()), true);
        }
    } else {
        statusLabel_->setStyleSheet(QStringLiteral("color:#b45309; font-size:12px; font-weight:600; background:transparent;"));
        statusLabel_->setText(res.message);
    }
}

void AigcStudioWidget::onSaveConfig() {
    aigc::ChatEndpointConfig chatCfg;
    const auto prov = static_cast<AigcProvider>(providerCombo_->currentData().toInt());
    chatCfg.provider = (prov == AigcProvider::WorkBuddyLocal) ? ChatProvider::WorkBuddyLocal
                       : (prov == AigcProvider::GeminiNativeImage) ? ChatProvider::GoogleGemini
                       : (prov == AigcProvider::ZhipuCogVideoX || prov == AigcProvider::ZhipuCogView) ? ChatProvider::ZhipuGlm
                       : (prov == AigcProvider::DashScopeWanxVideo || prov == AigcProvider::DashScopeWanx) ? ChatProvider::DashScopeQwen
                       : (prov == AigcProvider::SiliconFlowWanVideo || prov == AigcProvider::SiliconFlowFlux) ? ChatProvider::SiliconFlow
                       : (prov == AigcProvider::VolcengineSeedance || prov == AigcProvider::VolcengineSeedream) ? ChatProvider::VolcengineDoubao
                                                                                                               : ChatProvider::OpenAICompatible;
    chatCfg.apiBaseUrl = baseUrlInput_->text().trimmed().toStdString();
    chatCfg.imageModelName = modelCombo_->currentText().trimmed().toStdString();
    chatCfg.apiKey = aigc::LlmClient::sanitizeApiKey(apiKeyInput_->text()).toStdString();
    if (aigc::LlmClient::saveConfigToLocal(chatCfg)) {
        settingsHintLabel_->setStyleSheet(QStringLiteral("color:#059669; font-size:11.5px; font-weight:600;"));
        settingsHintLabel_->setText(QStringLiteral("✔ 已保存至本地 config/secrets.json。"));
    } else {
        settingsHintLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-size:11.5px; font-weight:600;"));
        settingsHintLabel_->setText(QStringLiteral("✖ 保存失败，请检查 config 目录权限。"));
    }
}

QString AigcStudioWidget::currentOutputLabel() const {
    const QString loc = locationInput_->text().trimmed();
    if (!loc.isEmpty()) return loc;
    const QString desc = descriptionEdit_->toPlainText().simplified().left(16);
    if (!desc.isEmpty()) return desc;
    return QStringLiteral("AI 创意短片");
}

void AigcStudioWidget::showEmptyCanvasHint() {
    playerStack_->setCurrentIndex(0);
    canvasLabel_->setText(
        QStringLiteral("在左侧上传拍摄照片并输入文字描述\n\n"
                       "点击「生成 AI 视频」即可在线预览与保存到本地\n"
                       "支持 WorkBuddy / 智谱 CogVideoX / 通义万相 / 豆包 Seedance 与免 Key 2.5D 模式"));
}

void AigcStudioWidget::runDemo() {
    if (descriptionEdit_->toPlainText().trimmed().isEmpty()) {
        if (diaryProvider_) {
            const auto diaries = diaryProvider_();
            for (const auto& d : diaries) {
                if (d.id == 2) {
                    locationInput_->setText(QString::fromStdString(d.destination));
                    descriptionEdit_->setPlainText(QString::fromStdString(d.content).left(240));
                    QStringList photos;
                    for (const auto& p : d.imagePaths) photos.append(QString::fromStdString(p));
                    addPhotoFiles(photos);
                    break;
                }
            }
        }
        if (descriptionEdit_->toPlainText().trimmed().isEmpty()) {
            locationInput_->setText(QStringLiteral("西湖"));
            descriptionEdit_->setPlainText(QStringLiteral("清晨薄雾笼罩湖面，镜头沿着苏堤缓慢推进，微风拂过垂柳与石桥，傍晚霞光映照雷峰塔。"));
        }
    }
    onGenerate();
}

void AigcStudioWidget::loadFromDiaryAndGenerate(const DiaryEntry& diary) {
    locationInput_->setText(QString::fromStdString(diary.destination));
    descriptionEdit_->setPlainText(QString::fromStdString(diary.content).left(500));
    QStringList photos;
    for (const auto& p : diary.imagePaths) photos.append(QString::fromStdString(p));
    uploadedPhotos_.clear();
    addPhotoFiles(photos);
    onGenerate();
}

void AigcStudioWidget::onGenerate() {
    const QString desc = descriptionEdit_->toPlainText().trimmed();
    if (uploadedPhotos_.isEmpty() && desc.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("请先上传至少一张拍摄照片，或输入一段画面描述文字。"));
        return;
    }

    aigc::AigcVideoRequest req;
    req.location = locationInput_->text().trimmed().toStdString();
    req.title = currentOutputLabel().toStdString();
    req.description = desc.toStdString();
    req.visualStyle = selectedStyleText().toStdString();
    for (const QString& p : uploadedPhotos_) {
        req.photoPaths.push_back(p.toStdString());
    }

    aigc::LlmEndpointConfig cfg;
    cfg.provider = static_cast<AigcProvider>(providerCombo_->currentData().toInt());
    if (!baseUrlInput_->text().trimmed().isEmpty()) {
        cfg.apiBaseUrl = baseUrlInput_->text().trimmed().toStdString();
    }
    if (!modelCombo_->currentText().trimmed().isEmpty()) {
        cfg.modelName = modelCombo_->currentText().trimmed().toStdString();
    }
    if (!apiKeyInput_->text().trimmed().isEmpty()) {
        cfg.apiKey = aigc::LlmClient::sanitizeApiKey(apiKeyInput_->text()).toStdString();
    }

    if (cfg.provider != AigcProvider::PollinationsFreeAI &&
        cfg.provider != AigcProvider::WorkBuddyLocal &&
        cfg.apiKey.empty()) {
        statusLabel_->setStyleSheet(QStringLiteral("color:#b45309; font-size:12px; font-weight:600; background:transparent;"));
        statusLabel_->setText(QStringLiteral("未填写 API Key，已自动切至免 Key 2.5D 模式生成预览。"));
        cfg.provider = AigcProvider::PollinationsFreeAI;
    }

    // 释放上一轮播放器占用，避免 Windows 文件锁
    stopPlayback();
    lastSavedFilePath_.clear();
    openFolderBtn_->setVisible(false);

    generateBtn_->setEnabled(false);
    saveLocalBtn_->setEnabled(false);
    playPauseBtn_->setEnabled(false);
    seekSlider_->setEnabled(false);
    progressBar_->setVisible(true);
    progressBar_->setRange(0, 4);
    progressBar_->setValue(0);

    currentLabel_ = currentOutputLabel().toStdString();
    currentStyle_ = req.visualStyle;
    currentAnim_ = aigc::AigcAnimator::generateFromRequest(
        req, cfg,
        [this](int cur, int total, const QString& msg) {
            progressBar_->setRange(0, std::max(1, total));
            progressBar_->setValue(cur);
            statusLabel_->setText(msg);
        });

    generateBtn_->setEnabled(true);
    progressBar_->setVisible(false);

    if (!currentAnim_.errorMessage.empty() && !currentAnim_.usedRemoteAi) {
        statusLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-size:12px; font-weight:600; background:transparent;"));
        statusLabel_->setText(QString::fromStdString(currentAnim_.providerSummary));
        statusLabel_->setToolTip(QString::fromStdString(currentAnim_.errorMessage));
    } else if (!currentAnim_.errorMessage.empty()) {
        statusLabel_->setStyleSheet(QStringLiteral("color:#b45309; font-size:12px; font-weight:600; background:transparent;"));
        statusLabel_->setText(QString::fromStdString(currentAnim_.providerSummary));
        statusLabel_->setToolTip(QString::fromStdString(currentAnim_.errorMessage));
    } else {
        statusLabel_->setStyleSheet(QStringLiteral("color:#0f172a; font-size:12px; font-weight:600; background:transparent;"));
        statusLabel_->setText(QString::fromStdString(currentAnim_.providerSummary));
        statusLabel_->setToolTip(QString());
    }

    storyboardList_->clear();
    for (const auto& f : currentAnim_.frames) {
        const QString tag = currentAnim_.hasRealVideo
                                ? QStringLiteral("真视频")
                                : (f.generatedByAi ? QStringLiteral("AI") : QStringLiteral("实拍"));
        storyboardList_->addItem(QStringLiteral("[%1] %2\n%3")
                                     .arg(tag,
                                          QString::fromStdString(f.sceneTitle),
                                          QString::fromStdString(f.narration)));
    }
    storyboardToggleBtn_->setEnabled(!currentAnim_.frames.empty());

    if (currentAnim_.hasRealVideo && !currentAnim_.exportedVideoPath.empty()) {
        lastSavedFilePath_ = QFileInfo(QString::fromStdString(currentAnim_.exportedVideoPath)).absoluteFilePath();
        openFolderBtn_->setVisible(true);
        saveLocalBtn_->setEnabled(true);
#ifdef HAVE_QT_MULTIMEDIA
        if (mediaPlayer_ && playerStack_) {
            playerStack_->setCurrentIndex(1);
            mediaPlayer_->setSource(QUrl::fromLocalFile(lastSavedFilePath_));
            mediaPlayer_->setLoops(QMediaPlayer::Infinite);
            mediaPlayer_->play();
            animPlaying_ = true;
            playPauseBtn_->setEnabled(true);
            playPauseBtn_->setText(QStringLiteral("暂停"));
            seekSlider_->setEnabled(true);
            muteBtn_->setVisible(true);
            return;
        }
#endif
    }

    muteBtn_->setVisible(false);
    playerStack_->setCurrentIndex(0);
    if (!currentAnim_.frames.empty()) {
        animFrameIdx_ = 0;
        animFrameProgress_ = 0.0;
        animPlaying_ = true;
        playPauseBtn_->setEnabled(true);
        playPauseBtn_->setText(QStringLiteral("暂停"));
        seekSlider_->setEnabled(true);
        saveLocalBtn_->setEnabled(true);
        animTimer_->start();
        renderCurrent2dFrame();
    }
}

void AigcStudioWidget::onTogglePlay() {
    if (currentAnim_.frames.empty() && !currentAnim_.hasRealVideo) return;
    animPlaying_ = !animPlaying_;

#ifdef HAVE_QT_MULTIMEDIA
    if (currentAnim_.hasRealVideo && mediaPlayer_ && playerStack_->currentIndex() == 1) {
        if (animPlaying_) {
            mediaPlayer_->play();
            playPauseBtn_->setText(QStringLiteral("暂停"));
        } else {
            mediaPlayer_->pause();
            playPauseBtn_->setText(QStringLiteral("播放"));
        }
        return;
    }
#endif

    if (animPlaying_) {
        playPauseBtn_->setText(QStringLiteral("暂停"));
        animTimer_->start();
    } else {
        playPauseBtn_->setText(QStringLiteral("播放"));
        animTimer_->stop();
    }
}

void AigcStudioWidget::onSeekSliderMoved(int value) {
    const double ratio = std::clamp(value / 1000.0, 0.0, 1.0);
#ifdef HAVE_QT_MULTIMEDIA
    if (currentAnim_.hasRealVideo && mediaPlayer_ && playerStack_->currentIndex() == 1) {
        const qint64 dur = mediaPlayer_->duration();
        if (dur > 0) {
            mediaPlayer_->setPosition(static_cast<qint64>(dur * ratio));
            updateTimeReadout(static_cast<qint64>(dur * ratio), dur);
        }
        return;
    }
#endif
    if (currentAnim_.frames.empty()) return;
    const int n = static_cast<int>(currentAnim_.frames.size());
    const double pos = ratio * n;
    animFrameIdx_ = std::clamp(static_cast<int>(std::floor(pos)), 0, n - 1);
    animFrameProgress_ = std::clamp(pos - animFrameIdx_, 0.0, 0.999);
    renderCurrent2dFrame();
}

void AigcStudioWidget::onToggleMute() {
#ifdef HAVE_QT_MULTIMEDIA
    if (!audioOutput_) return;
    muted_ = !muted_;
    audioOutput_->setMuted(muted_);
    muteBtn_->setText(muted_ ? QStringLiteral("取消静音") : QStringLiteral("静音"));
#endif
}

void AigcStudioWidget::updateTimeReadout(qint64 currentMs, qint64 totalMs) {
    if (!timeLabel_) return;
    timeLabel_->setText(formatMs(currentMs) + QStringLiteral(" / ") + formatMs(totalMs));
}

void AigcStudioWidget::renderCurrent2dFrame() {
    if (currentAnim_.frames.empty()) return;
    const int n = static_cast<int>(currentAnim_.frames.size());
    const auto& frame = currentAnim_.frames[static_cast<size_t>(animFrameIdx_)];
    const auto* nextFrame = (n > 1) ? &currentAnim_.frames[static_cast<size_t>((animFrameIdx_ + 1) % n)] : nullptr;

    const QSize targetSize = canvasLabel_->size();
    const int w = std::max(560, targetSize.width());
    const int h = std::max(315, targetSize.height());
    const QImage img = aigc::AigcAnimator::renderAnimatedFrame(
        frame, nextFrame, currentLabel_, currentStyle_, animFrameProgress_, n, w, h);
    QPixmap pm = QPixmap::fromImage(img);
    if (targetSize.width() > 100 && targetSize.height() > 100 && pm.size() != targetSize) {
        pm = pm.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    canvasLabel_->setPixmap(pm);

    if (storyboardList_->currentRow() != animFrameIdx_) {
        const QSignalBlocker blocker(storyboardList_);
        storyboardList_->setCurrentRow(animFrameIdx_);
    }

    const qint64 totalMs = static_cast<qint64>(n) * k2dSceneMs;
    const qint64 curMs = static_cast<qint64>((animFrameIdx_ + animFrameProgress_) * k2dSceneMs);
    if (!sliderDragging_) {
        const QSignalBlocker b(seekSlider_);
        seekSlider_->setValue(static_cast<int>(std::clamp(curMs * 1000 / std::max<qint64>(1, totalMs), 0LL, 1000LL)));
    }
    updateTimeReadout(curMs, totalMs);
}

void AigcStudioWidget::onTick() {
    if (currentAnim_.frames.empty()) return;
    const int n = static_cast<int>(currentAnim_.frames.size());
    renderCurrent2dFrame();

    animFrameProgress_ += 0.0085;
    if (animFrameProgress_ >= 1.0) {
        animFrameProgress_ = 0.0;
        animFrameIdx_ = (animFrameIdx_ + 1) % n;
    }
}

void AigcStudioWidget::onSaveLocal() {
    if (currentAnim_.frames.empty() && !currentAnim_.hasRealVideo) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先生成视频后再保存。"));
        return;
    }
    const QString docsDir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    const QString baseDir = docsDir.isEmpty() ? QDir::currentPath() : docsDir;
    const QString defaultName = QStringLiteral("travel_ai_%1.mp4")
                                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    const QString chosen = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("保存视频到本地"),
        QDir(baseDir).filePath(defaultName),
        QStringLiteral("MP4 视频 (*.mp4);;AVI 视频 (*.avi)"));
    if (chosen.isEmpty()) return;

    saveLocalBtn_->setEnabled(false);
    generateBtn_->setEnabled(false);
    progressBar_->setVisible(true);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);

    const std::string savedPath = aigc::AigcAnimator::exportAnimationToFile(
        currentAnim_, currentLabel_, currentStyle_, chosen.toStdString(),
        [this](int cur, int total, const QString& msg) {
            progressBar_->setRange(0, std::max(1, total));
            progressBar_->setValue(cur);
            statusLabel_->setText(msg);
        });

    progressBar_->setVisible(false);
    saveLocalBtn_->setEnabled(true);
    generateBtn_->setEnabled(true);

    if (savedPath.empty()) {
        QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("无法写入目标路径，请检查磁盘空间和权限。"));
        return;
    }
    lastSavedFilePath_ = QString::fromStdString(savedPath);
    openFolderBtn_->setVisible(true);
    const bool convertedToAvi = chosen.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive) &&
                                lastSavedFilePath_.endsWith(QStringLiteral(".avi"), Qt::CaseInsensitive);
    const QString msg = convertedToAvi
                            ? QStringLiteral("未检测到 ffmpeg，已自动保存为原生 24fps AVI 视频：\n%1").arg(lastSavedFilePath_)
                            : QStringLiteral("视频已保存至：\n%1").arg(lastSavedFilePath_);
    statusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-size:12px; font-weight:600; background:transparent;"));
    statusLabel_->setText(QStringLiteral("已保存：%1").arg(QFileInfo(lastSavedFilePath_).fileName()));
    statusLabel_->setToolTip(lastSavedFilePath_);
    QMessageBox::information(this, QStringLiteral("保存完成"), msg);
}

void AigcStudioWidget::onOpenFolder() {
    if (lastSavedFilePath_.isEmpty()) return;
    const QString dir = QFileInfo(lastSavedFilePath_).absolutePath();
    if (!dir.isEmpty() && QDir(dir).exists()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    }
}

void AigcStudioWidget::onToggleStoryboard() {
    const bool show = storyboardList_->isHidden();
    storyboardList_->setVisible(show);
    storyboardToggleBtn_->setText(show ? QStringLiteral("收起分镜") : QStringLiteral("分镜脚本"));
}

}  // namespace travel::ui
