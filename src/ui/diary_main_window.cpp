#include "ui/diary_main_window.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPixmap>
#include <QSplitter>
#include <QUrl>
#include <QVBoxLayout>
#include <sstream>

#include "aigc/llm_client.h"
#include "app_theme.h"
#include "core/compression.h"

namespace travel::ui {

namespace {

std::vector<std::string> splitTags(const QString& raw) {
    std::vector<std::string> tags;
    QString normalized = raw;
    normalized.replace("，", ",").replace(" ", ",");
    for (const QString& part : normalized.split(',', Qt::SkipEmptyParts)) {
        QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            tags.push_back(trimmed.toStdString());
        }
    }
    return tags;
}

}  // namespace

DiaryMainWindow::DiaryMainWindow(QWidget* parent) : QMainWindow(parent) {
    QDir().mkpath("data");
    storagePath_ = "data/diaries.tdat";
    if (!diaryService_.loadFromFile(storagePath_)) {
        diaryService_.seedSampleData();
        diaryService_.saveToFile(storagePath_, CompressionAlgo::Huffman);
    }

    setupUi();
    onRefreshRecommend();
    refreshAigcDiarySelector();
}

DiaryMainWindow::~DiaryMainWindow() {
    saveRepository();
}

void DiaryMainWindow::saveRepository() {
    diaryService_.saveToFile(storagePath_, CompressionAlgo::Huffman);
}

void DiaryMainWindow::setupUi() {
    setWindowTitle("个性化旅游系统 · 旅游日记社区与 AIGC 动画");
    resize(1220, 780);

    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(16, 12, 16, 12);
    rootLayout->setSpacing(10);

    // 顶部多用户状态栏
    auto* topBar = new QHBoxLayout();
    auto* titleLabel = new QLabel("旅游日记社区 · 无损压缩 · AIGC 旅游动画");
    titleLabel->setStyleSheet("font-size: 18px; font-weight: 800; color: #0f172a;");
    topBar->addWidget(titleLabel);
    topBar->addStretch();

    topBar->addWidget(new QLabel("当前用户:"));
    userCombo_ = new QComboBox();
    userCombo_->setMinimumWidth(190);
    userCombo_->addItems({"RobyYoung (u02)", "陈烨翔 (u01)", "林晓晴 (u03)", "周子涵 (u04)", "赵明轩 (u05)"});
    topBar->addWidget(userCombo_);

    topBar->addWidget(new QLabel("个人兴趣:"));
    interestInput_ = new QLineEdit("摄影,校园,历史");
    interestInput_->setFixedWidth(160);
    topBar->addWidget(interestInput_);

    statusBadge_ = new QLabel(QString("已加载 %1 篇压缩日记").arg(diaryService_.count()));
    statusBadge_->setStyleSheet("background:#ede9fe; color:#6d28d9; padding:5px 12px; border-radius:12px; font-weight:700; font-size:12px;");
    topBar->addWidget(statusBadge_);
    rootLayout->addLayout(topBar);

    mainTabs_ = new QTabWidget();
    mainTabs_->addTab(createCommunityTab(), "① 真实游记与游客评价");
    mainTabs_->addTab(createWriteTab(), "② 撰写游记与无损压缩");
    mainTabs_->addTab(createAigcTab(), "③ AIGC 真 AI 旅游动画");
    mainTabs_->addTab(createBenchmarkTab(), "④ 算法性能对比实验台");
    rootLayout->addWidget(mainTabs_, 1);

    setCentralWidget(central);
}

QWidget* DiaryMainWindow::createCommunityTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);

    // 查询与推荐控制面板
    auto* ctrlBox = new QGroupBox("智能推荐与高效查询（杜绝 O(n) 扫描）");
    auto* ctrlGrid = new QVBoxLayout(ctrlBox);

    auto* row1 = new QHBoxLayout();
    row1->addWidget(new QLabel("推荐排序策略:"));
    sortModeCombo_ = new QComboBox();
    sortModeCombo_->addItems({"按热度 (浏览量)", "按评分 (均分)", "按个人兴趣+热度+评分综合"});
    row1->addWidget(sortModeCombo_);

    row1->addWidget(new QLabel("Top-K:"));
    topKSpin_ = new QSpinBox();
    topKSpin_->setRange(1, 50);
    topKSpin_->setValue(10);
    row1->addWidget(topKSpin_);

    auto* recBtn = new QPushButton("最小堆 Top-K 推荐");
    connect(recBtn, &QPushButton::clicked, this, &DiaryMainWindow::onRefreshRecommend);
    row1->addWidget(recBtn);

    row1->addSpacing(16);
    row1->addWidget(new QLabel("目的地查询:"));
    destSearchInput_ = new QLineEdit();
    destSearchInput_->setPlaceholderText("如：北京邮电大学 / 故宫博物院 / 杭州西湖");
    row1->addWidget(destSearchInput_, 1);
    auto* destBtn = new QPushButton("按目的地查");
    connect(destBtn, &QPushButton::clicked, this, &DiaryMainWindow::onSearchDestination);
    row1->addWidget(destBtn);
    ctrlGrid->addLayout(row1);

    auto* row2 = new QHBoxLayout();
    row2->addWidget(new QLabel("精确标题查:"));
    exactTitleInput_ = new QLineEdit();
    exactTitleInput_->setPlaceholderText("输入完整日记标题");
    row2->addWidget(exactTitleInput_, 1);
    exactAlgoCombo_ = new QComboBox();
    exactAlgoCombo_->addItems({"HashTable O(1)", "SkipList O(log n)"});
    row2->addWidget(exactAlgoCombo_);
    auto* exactBtn = new QPushButton("精确查询");
    connect(exactBtn, &QPushButton::clicked, this, &DiaryMainWindow::onExactTitleSearch);
    row2->addWidget(exactBtn);

    row2->addSpacing(12);
    row2->addWidget(new QLabel("全文检索:"));
    fullTextInput_ = new QLineEdit();
    fullTextInput_->setPlaceholderText("支持多关键词空格分隔，如：银杏 摄影");
    row2->addWidget(fullTextInput_, 1);
    fullTextAlgoCombo_ = new QComboBox();
    fullTextAlgoCombo_->addItems({"倒排索引 (HashTable)", "KMP", "Boyer-Moore", "AC自动机"});
    row2->addWidget(fullTextAlgoCombo_);
    auto* ftBtn = new QPushButton("全文检索");
    connect(ftBtn, &QPushButton::clicked, this, &DiaryMainWindow::onFullTextSearch);
    row2->addWidget(ftBtn);
    ctrlGrid->addLayout(row2);

    searchStatsLabel_ = new QLabel("就绪：点击表格条目可阅读详情（自动增加浏览量热度）并评分。");
    searchStatsLabel_->setStyleSheet("color: #475569; padding-top: 2px;");
    ctrlGrid->addWidget(searchStatsLabel_);

    layout->addWidget(ctrlBox);

    // 下方左右分栏：左侧日记列表，右侧详情与评分
    auto* splitter = new QSplitter(Qt::Horizontal);

    diaryTable_ = new QTableWidget(0, 7);
    diaryTable_->setHorizontalHeaderLabels({"ID", "日记标题", "目的地", "作者", "热度", "评分", "压缩方式/大小"});
    diaryTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    diaryTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    diaryTable_->setColumnWidth(0, 38);
    diaryTable_->setColumnWidth(2, 88);
    diaryTable_->setColumnWidth(3, 82);
    diaryTable_->setColumnWidth(4, 58);
    diaryTable_->setColumnWidth(5, 56);
    diaryTable_->setColumnWidth(6, 132);
    diaryTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    diaryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    diaryTable_->setAlternatingRowColors(true);
    diaryTable_->setShowGrid(false);
    diaryTable_->verticalHeader()->setVisible(false);
    diaryTable_->verticalHeader()->setDefaultSectionSize(38);
    connect(diaryTable_, &QTableWidget::cellClicked, this, &DiaryMainWindow::onDiarySelected);
    splitter->addWidget(diaryTable_);

    auto* rightPanel = new QWidget();
    auto* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(6, 0, 0, 0);

    detailBrowser_ = new QTextBrowser();
    detailBrowser_->setPlaceholderText("点击左侧任意旅游日记查看全文、标签与压缩统计...");
    rightLayout->addWidget(detailBrowser_, 1);

    auto* rateBar = new QHBoxLayout();
    commentInput_ = new QLineEdit();
    commentInput_->setPlaceholderText("写下你的真实游览评价或避坑建议（可选）...");
    rateBar->addWidget(commentInput_, 1);
    rateBar->addWidget(new QLabel("评分:"));
    rateSpin_ = new QDoubleSpinBox();
    rateSpin_->setRange(1.0, 5.0);
    rateSpin_->setSingleStep(0.5);
    rateSpin_->setValue(5.0);
    rateBar->addWidget(rateSpin_);
    auto* rateBtn = new QPushButton("发表评价与评分");
    connect(rateBtn, &QPushButton::clicked, this, &DiaryMainWindow::onSubmitRating);
    connect(commentInput_, &QLineEdit::returnPressed, this, &DiaryMainWindow::onSubmitRating);
    rateBar->addWidget(rateBtn);
    rightLayout->addLayout(rateBar);

    splitter->addWidget(rightPanel);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);

    return page;
}

QWidget* DiaryMainWindow::createWriteTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);

    auto* formBox = new QGroupBox("撰写旅游日记（支持文字、图片、视频路径记录与无损压缩存储）");
    auto* form = new QFormLayout(formBox);

    writeTitleInput_ = new QLineEdit();
    writeTitleInput_->setPlaceholderText("例如：北邮沙河校区春日骑行日记");
    form->addRow("日记标题:", writeTitleInput_);

    writeDestInput_ = new QLineEdit();
    writeDestInput_->setPlaceholderText("例如：北京邮电大学");
    form->addRow("旅游目的地:", writeDestInput_);

    writeTagsInput_ = new QLineEdit();
    writeTagsInput_->setPlaceholderText("多个标签用逗号分隔，例如：校园,骑行,摄影");
    form->addRow("兴趣标签:", writeTagsInput_);

    compressAlgoCombo_ = new QComboBox();
    compressAlgoCombo_->addItems({"Huffman 无损压缩", "LZ77 滑动窗口无损压缩"});
    form->addRow("持久化压缩算法:", compressAlgoCombo_);

    writeContentEdit_ = new QTextEdit();
    writeContentEdit_->setPlaceholderText("写下你的游览路线、风景感受、美食推荐...");
    writeContentEdit_->setMinimumHeight(180);
    form->addRow("日记正文:", writeContentEdit_);

    auto* mediaRow = new QHBoxLayout();
    auto* addImgBtn = new QPushButton("添加照片");
    auto* addVidBtn = new QPushButton("添加视频");
    connect(addImgBtn, &QPushButton::clicked, this, &DiaryMainWindow::onAddImage);
    connect(addVidBtn, &QPushButton::clicked, this, &DiaryMainWindow::onAddVideo);
    mediaRow->addWidget(addImgBtn);
    mediaRow->addWidget(addVidBtn);
    mediaRow->addStretch();
    form->addRow("多媒体附件:", mediaRow);

    mediaList_ = new QListWidget();
    mediaList_->setMaximumHeight(90);
    form->addRow("已添加媒体:", mediaList_);

    layout->addWidget(formBox);

    auto* actionRow = new QHBoxLayout();
    auto* previewBtn = new QPushButton("对比 Huffman vs LZ77 压缩效果");
    auto* publishBtn = new QPushButton("发布并无损压缩保存");
    connect(previewBtn, &QPushButton::clicked, this, &DiaryMainWindow::onPreviewCompression);
    connect(publishBtn, &QPushButton::clicked, this, &DiaryMainWindow::onPublishDiary);
    actionRow->addWidget(previewBtn);
    actionRow->addWidget(publishBtn);
    actionRow->addStretch();
    layout->addLayout(actionRow);

    compressionPreviewLabel_ = new QLabel("提示：点击“对比压缩效果”可实时查看两种自研无损压缩算法的字节数、压缩率与无损校验结果。");
    compressionPreviewLabel_->setWordWrap(true);
    compressionPreviewLabel_->setStyleSheet("background:#ffffff; border:1px solid #cbd5e1; border-radius:6px; padding:10px; color:#0f172a;");
    layout->addWidget(compressionPreviewLabel_);
    layout->addStretch();

    return page;
}

QWidget* DiaryMainWindow::createAigcTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);
    layout->setSpacing(8);

    auto* ctrlBox = new QGroupBox("真 AI 视觉大模型配置（自动识别 Gemini / 智谱 / 通义万相 / 豆包 / FLUX / OpenAI · 自动同步对话页密钥）");
    auto* ctrlVBox = new QVBoxLayout(ctrlBox);
    ctrlVBox->setSpacing(7);

    // 第一行：选择游记 + 视觉画风 + 智能识别状态徽标
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(8);
    row1->addWidget(new QLabel("选择游记:"));
    aigcDiaryCombo_ = new QComboBox();
    row1->addWidget(aigcDiaryCombo_, 2);

    row1->addWidget(new QLabel("视觉画风:"));
    aigcStyleCombo_ = new QComboBox();
    aigcStyleCombo_->addItems({"新海诚/宫崎骏动画风", "电影胶片写实风", "中国水墨丹青风", "赛博朋克光影风"});
    row1->addWidget(aigcStyleCombo_, 1);

    aigcDetectBadge_ = new QLabel("✦ 免 Key 实时 AI 扩散生图就绪");
    aigcDetectBadge_->setStyleSheet(
        "background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe; padding:4px 11px;"
        "border-radius:11px; font-size:11.5px; font-weight:700;");
    row1->addWidget(aigcDetectBadge_);
    ctrlVBox->addLayout(row1);

    // 第二行：视觉引擎 + 视觉大模型下拉选择（可编辑）+ 拉取可用模型 + 生成动画主按钮
    auto* row2 = new QHBoxLayout();
    row2->setSpacing(8);
    row2->addWidget(new QLabel("视觉引擎:"));
    aigcProviderCombo_ = new QComboBox();
    for (int p = 0; p <= static_cast<int>(AigcProvider::OpenAICompatible); ++p) {
        const auto prov = static_cast<AigcProvider>(p);
        aigcProviderCombo_->addItem(aigc::LlmClient::aigcProviderDisplayName(prov), p);
    }
    aigcProviderCombo_->setMinimumWidth(215);
    row2->addWidget(aigcProviderCombo_);

    row2->addWidget(new QLabel("视觉大模型:"));
    aigcModelCombo_ = new QComboBox();
    aigcModelCombo_->setEditable(true);
    aigcModelCombo_->setMinimumWidth(220);
    row2->addWidget(aigcModelCombo_, 1);

    aigcPullModelsBtn_ = new QPushButton("拉取可用模型");
    aigcPullModelsBtn_->setProperty("role", "accent");
    aigcPullModelsBtn_->setCursor(Qt::PointingHandCursor);
    row2->addWidget(aigcPullModelsBtn_);

    generateBtn_ = new QPushButton("生成真实 AI 旅游动画");
    generateBtn_->setProperty("role", "purple");
    generateBtn_->setMinimumHeight(34);
    generateBtn_->setCursor(Qt::PointingHandCursor);
    connect(generateBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onGenerateAigc);
    row2->addWidget(generateBtn_);
    ctrlVBox->addLayout(row2);

    // 第三行：接口地址 + API Key（支持粘贴后自动识别厂商与模型）+ 显示密钥开关
    auto* row3 = new QHBoxLayout();
    row3->setSpacing(8);
    row3->addWidget(new QLabel("接口地址:"));
    aigcBaseUrlInput_ = new QLineEdit();
    aigcBaseUrlInput_->setPlaceholderText("留空使用官方默认地址；粘贴代理/中转 Base URL 将自动识别引擎");
    row3->addWidget(aigcBaseUrlInput_, 2);

    row3->addWidget(new QLabel("API Key:"));
    aigcApiKeyInput_ = new QLineEdit();
    aigcApiKeyInput_->setEchoMode(QLineEdit::Password);
    aigcApiKeyInput_->setPlaceholderText("免Key模式留空；粘贴 Gemini (AIza...) / 智谱 / 硅基流动 / OpenAI Key 将自动识别");
    row3->addWidget(aigcApiKeyInput_, 2);

    auto* showAigcKeyChk = new QCheckBox("显示");
    connect(showAigcKeyChk, &QCheckBox::toggled, this, [this](bool on) {
        aigcApiKeyInput_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    row3->addWidget(showAigcKeyChk);
    ctrlVBox->addLayout(row3);

    auto refreshModelsForProvider = [this](AigcProvider prov) {
        aigcModelCombo_->clear();
        aigcModelCombo_->addItems(aigc::LlmClient::presetAigcModels(prov));
        aigcBaseUrlInput_->setPlaceholderText(
            QString("默认 %1（支持填代理/中转地址）").arg(aigc::LlmClient::defaultAigcBaseUrl(prov)));
    };

    connect(aigcProviderCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, refreshModelsForProvider](int) {
                const auto prov = static_cast<AigcProvider>(aigcProviderCombo_->currentData().toInt());
                refreshModelsForProvider(prov);
            });

    // 实时智能识别：用户输入/粘贴 API Key 或 Base URL 时自动判定对应视觉平台并切换大模型清单
    auto runSmartDetect = [this, refreshModelsForProvider]() {
        AigcProvider detected = AigcProvider::PollinationsFreeAI;
        QString reason;
        if (aigc::LlmClient::detectAigcProvider(aigcApiKeyInput_->text(), aigcBaseUrlInput_->text(), &detected, &reason)) {
            const int idx = aigcProviderCombo_->findData(static_cast<int>(detected));
            if (idx >= 0 && aigcProviderCombo_->currentIndex() != idx) {
                const QSignalBlocker blocker(aigcProviderCombo_);
                aigcProviderCombo_->setCurrentIndex(idx);
                refreshModelsForProvider(detected);
            }
            const bool isFree = (detected == AigcProvider::PollinationsFreeAI);
            aigcDetectBadge_->setText(QString("✦ ") + reason);
            aigcDetectBadge_->setStyleSheet(
                isFree ? "background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe; padding:4px 11px; border-radius:11px; font-size:11.5px; font-weight:700;"
                       : "background:#ecfdf5; color:#047857; border:1px solid #6ee7b7; padding:4px 11px; border-radius:11px; font-size:11.5px; font-weight:700;");
        }
    };
    connect(aigcApiKeyInput_, &QLineEdit::textChanged, this, runSmartDetect);
    connect(aigcBaseUrlInput_, &QLineEdit::editingFinished, this, runSmartDetect);

    // 在线拉取可用视觉大模型列表
    connect(aigcPullModelsBtn_, &QPushButton::clicked, this, [this]() {
        const auto prov = static_cast<AigcProvider>(aigcProviderCombo_->currentData().toInt());
        aigcPullModelsBtn_->setEnabled(false);
        aigcProviderLabel_->setStyleSheet("color:#2563eb; font-weight:600;");
        aigcProviderLabel_->setText("正在测试视觉接口连通性并拉取可用大模型列表...");
        QCoreApplication::processEvents();

        const auto res = aigc::LlmClient::listAigcModels(prov, aigcBaseUrlInput_->text(), aigcApiKeyInput_->text());
        aigcPullModelsBtn_->setEnabled(true);
        if (!res.models.isEmpty()) {
            const QString prev = aigcModelCombo_->currentText().trimmed();
            aigcModelCombo_->clear();
            aigcModelCombo_->addItems(res.models);
            if (!prev.isEmpty() && res.models.contains(prev)) aigcModelCombo_->setCurrentText(prev);
        }
        if (res.ok) {
            aigcProviderLabel_->setStyleSheet("color:#059669; font-weight:700;");
            aigcProviderLabel_->setText("✔ " + res.message);
        } else {
            aigcProviderLabel_->setStyleSheet("color:#b45309; font-weight:600;");
            aigcProviderLabel_->setText("提示：" + res.message);
        }
    });

    // 初始化默认模型清单并自动同步本地已保存的密钥（例如对话页已保存的 Gemini Key）
    refreshModelsForProvider(AigcProvider::PollinationsFreeAI);
    syncAigcConfigFromSaved();

    auto* statusRow = new QHBoxLayout();
    aigcProviderLabel_ = new QLabel("就绪：选择一篇游记，点击「生成真实 AI 旅游动画」将实时调用 AI 模型逐幕绘制高清场景并合成运镜动画。");
    aigcProviderLabel_->setStyleSheet("color:#334155; font-weight:600;");
    statusRow->addWidget(aigcProviderLabel_, 1);

    aigcProgressBar_ = new QProgressBar();
    aigcProgressBar_->setRange(0, 4);
    aigcProgressBar_->setValue(0);
    aigcProgressBar_->setFixedWidth(180);
    aigcProgressBar_->setVisible(false);
    statusRow->addWidget(aigcProgressBar_);
    ctrlVBox->addLayout(statusRow);

    layout->addWidget(ctrlBox);

    auto* contentRow = new QHBoxLayout();

    auto* leftCol = new QVBoxLayout();
    aigcCanvasLabel_ = new QLabel("点击上方「生成真实 AI 旅游动画」\n将实时调用扩散模型绘制 4 幕高清景区画面并播放 25fps 运镜动画");
    aigcCanvasLabel_->setFixedSize(760, 420);
    aigcCanvasLabel_->setAlignment(Qt::AlignCenter);
    aigcCanvasLabel_->setStyleSheet("background:#0b1324; color:#cbd5e1; border-radius:14px; font-size:14px; border:2px solid #1e293b;");
    applyCardShadow(aigcCanvasLabel_, 22, 5, 28);
    leftCol->addWidget(aigcCanvasLabel_);

    auto* playRow = new QHBoxLayout();
    playPauseBtn_ = new QPushButton("播放 / 暂停");
    playPauseBtn_->setEnabled(false);
    connect(playPauseBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onTogglePlayAigc);

    auto* exportBtn = new QPushButton("导出 AI 动画 (MP4 / 高清帧)");
    exportBtn->setProperty("role", "accent");
    connect(exportBtn, &QPushButton::clicked, this, &DiaryMainWindow::onExportAigc);

    openVideoBtn_ = new QPushButton("播放 CogVideoX 真实 MP4");
    openVideoBtn_->setProperty("role", "secondary");
    openVideoBtn_->setVisible(false);
    connect(openVideoBtn_, &QPushButton::clicked, this, [this]() {
        if (!currentAnim_.exportedVideoPath.empty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(currentAnim_.exportedVideoPath)));
        }
    });

    playRow->addWidget(playPauseBtn_);
    playRow->addWidget(exportBtn);
    playRow->addWidget(openVideoBtn_);
    playRow->addStretch();
    leftCol->addLayout(playRow);
    contentRow->addLayout(leftCol);

    auto* rightBox = new QGroupBox("AI 分镜画面与提示词（点击切换分镜）");
    auto* rightLayout = new QVBoxLayout(rightBox);
    storyboardList_ = new QListWidget();
    storyboardList_->setWordWrap(true);
    storyboardList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    storyboardList_->setSpacing(4);
    connect(storyboardList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < static_cast<int>(currentAnim_.frames.size()) && row != animFrameIdx_) {
            animFrameIdx_ = row;
            animFrameProgress_ = 0.0;
            onAigcTick();
        }
    });
    rightLayout->addWidget(storyboardList_);
    contentRow->addWidget(rightBox, 1);

    layout->addLayout(contentRow, 1);

    animTimer_ = new QTimer(this);
    animTimer_->setInterval(40);  // 25 FPS 流畅运镜
    connect(animTimer_, &QTimer::timeout, this, &DiaryMainWindow::onAigcTick);

    return page;
}

QWidget* DiaryMainWindow::createBenchmarkTab() {
    auto* page = new QWidget();
    auto* layout = new QVBoxLayout(page);

    auto* topRow = new QHBoxLayout();
    auto* desc = new QLabel("一键实测成员 C 自研算法性能：HashTable vs SkipList、MinHeap Top-10 vs QuickSort、倒排索引 vs KMP vs BM vs AC自动机、Huffman vs LZ77。");
    desc->setWordWrap(true);
    topRow->addWidget(desc, 1);
    auto* runBtn = new QPushButton("立即运行全量基准测试");
    connect(runBtn, &QPushButton::clicked, this, &DiaryMainWindow::onRunBenchmarks);
    topRow->addWidget(runBtn);
    layout->addLayout(topRow);

    benchTable_ = new QTableWidget(0, 5);
    benchTable_->setHorizontalHeaderLabels({"测试类别", "自研算法", "测试规模", "实测耗时 (ms)", "关键指标 / 压缩率"});
    benchTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    benchTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    benchTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(benchTable_, 1);

    return page;
}

void DiaryMainWindow::populateDiaryTable(const std::vector<DiaryEntry>& entries) {
    currentDisplayed_ = entries;
    diaryTable_->setRowCount(static_cast<int>(entries.size()));
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const auto& e = entries[static_cast<size_t>(i)];
        diaryTable_->setItem(i, 0, new QTableWidgetItem(QString::number(e.id)));
        diaryTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(e.title)));
        diaryTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(e.destination)));
        diaryTable_->setItem(i, 3, new QTableWidgetItem(QString::fromStdString(e.authorName)));
        diaryTable_->setItem(i, 4, new QTableWidgetItem(QString::number(e.views)));
        diaryTable_->setItem(i, 5, new QTableWidgetItem(QString::number(e.averageRating(), 'f', 2)));
        QString compStr = QString("%1 (%2B / %3B)")
                              .arg(QString::fromStdString(compressionAlgoName(e.compressionAlgo)))
                              .arg(e.compressedContentBytes)
                              .arg(e.originalContentBytes);
        diaryTable_->setItem(i, 6, new QTableWidgetItem(compStr));
    }
    diaryTable_->resizeColumnToContents(0);
    diaryTable_->resizeColumnToContents(4);
    diaryTable_->resizeColumnToContents(5);
    statusBadge_->setText(QString("已加载 %1 篇压缩日记").arg(diaryService_.count()));
    if (!entries.empty()) {
        diaryTable_->selectRow(0);
        selectedDiaryId_ = entries[0].id;
        showDiaryDetail(entries[0]);
    }
}

void DiaryMainWindow::showDiaryDetail(const DiaryEntry& e) {
    QString tagsHtml;
    for (const auto& t : e.tags) {
        tagsHtml += QString("<span style='background:#e0f2fe;color:#0369a1;padding:3px 9px;border-radius:10px;font-size:12px;font-weight:600;'>#%1</span>&nbsp;")
                        .arg(QString::fromStdString(t));
    }
    QString mediaHtml;
    if (!e.imagePaths.empty() || !e.videoPaths.empty()) {
        mediaHtml = "<div style='background:#f8fafc;border:1px solid #e2e8f0;border-radius:8px;padding:10px;margin-top:12px;'>"
                    "<b style='color:#0f172a;'>多媒体附件</b><br/>";
        for (const auto& img : e.imagePaths) {
            mediaHtml += QString("<span style='color:#334155;'>📷 %1</span><br/>").arg(QString::fromStdString(img));
        }
        for (const auto& vid : e.videoPaths) {
            mediaHtml += QString("<span style='color:#334155;'>🎬 %1</span><br/>").arg(QString::fromStdString(vid));
        }
        mediaHtml += "</div>";
    }

    QString commentsHtml;
    if (!e.comments.empty()) {
        commentsHtml = "<p style='margin-top:14px;margin-bottom:6px;font-size:14px;font-weight:bold;color:#0f172a;'>"
                       "💬 真实游客评价与避坑点评（" + QString::number(e.comments.size()) + " 条）</p>";
        for (const auto& c : e.comments) {
            commentsHtml += QString(
                "<table width='100%' cellspacing='0' cellpadding='8' bgcolor='#ffffff' style='border:1px solid #e2e8f0;margin-bottom:6px;'>"
                "<tr><td>"
                "<span style='font-weight:bold;color:#1e3a8a;'>%1</span> "
                "<span style='color:#d97706;font-weight:bold;'>★ %2</span> "
                "<span style='font-size:11px;color:#64748b;'>· %3 · %4</span><br/>"
                "<span style='font-size:13px;color:#334155;'>%5</span>"
                "</td></tr></table>")
                .arg(QString::fromStdString(c.author).toHtmlEscaped())
                .arg(QString::number(c.rating, 'f', 1))
                .arg(QString::fromStdString(c.source).toHtmlEscaped())
                .arg(QString::fromStdString(c.date).toHtmlEscaped())
                .arg(QString::fromStdString(c.content).toHtmlEscaped());
        }
    }

    const QString sourceBadge = e.sourceInfo.empty()
                                    ? QStringLiteral("本站游客原创分享")
                                    : QString::fromStdString(e.sourceInfo);
    const int pct = std::min(100, std::max(4, static_cast<int>(e.compressionRatio() * 100.0)));
    QString html = QString(
        "<table width='100%' cellspacing='0' cellpadding='14' bgcolor='#1e3a8a'>"
        "<tr><td>"
        "<span style='font-size:11px;color:#bfdbfe;'>📍 %2 &nbsp;·&nbsp; ✍️ %3 &nbsp;·&nbsp; 📰 %15</span><br/>"
        "<span style='font-size:17px;font-weight:bold;color:#ffffff;'>%1</span><br/>"
        "<span style='font-size:12px;color:#e0f2fe;'>🔥 热度 <b>%4</b> &nbsp;&nbsp;|&nbsp;&nbsp; ⭐ 评分 <b>%5</b>（%6 人评）</span>"
        "</td></tr></table>"
        "<p style='margin-top:10px;margin-bottom:10px;'>%7</p>"
        "<table width='100%' cellspacing='0' cellpadding='12' bgcolor='#f8fafc'>"
        "<tr><td style='line-height:1.8;font-size:13.5px;color:#1e293b;'>%8</td></tr></table>"
        "%9"
        "%16"
        "<p style='margin-top:12px;font-size:12px;color:#334155;'>"
        "<b>📦 无损压缩存储：%10</b>（%11 B → %12 B，压缩比 %13%）</p>"
        "<table width='100%' cellspacing='0' cellpadding='0' bgcolor='#e2e8f0'>"
        "<tr><td width='%14%' bgcolor='#2563eb' height='8'></td><td height='8'></td></tr>"
        "</table>"
    )
        .arg(QString::fromStdString(e.title))
        .arg(QString::fromStdString(e.destination))
        .arg(QString::fromStdString(e.authorName))
        .arg(e.views)
        .arg(QString::number(e.averageRating(), 'f', 2))
        .arg(e.ratingCount)
        .arg(tagsHtml)
        .arg(QString::fromStdString(e.content).toHtmlEscaped().replace("\n", "<br/>"))
        .arg(mediaHtml)
        .arg(QString::fromStdString(compressionAlgoName(e.compressionAlgo)))
        .arg(e.originalContentBytes)
        .arg(e.compressedContentBytes)
        .arg(QString::number(e.compressionRatio() * 100.0, 'f', 1))
        .arg(pct)
        .arg(sourceBadge.toHtmlEscaped())
        .arg(commentsHtml);

    detailBrowser_->setHtml(html);
}

void DiaryMainWindow::onRefreshRecommend() {
    auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    auto interests = splitTags(interestInput_->text());
    auto list = diaryService_.recommendTopK(static_cast<size_t>(topKSpin_->value()), mode, interests);
    populateDiaryTable(list);
    searchStatsLabel_->setText(QString("最小堆 Top-%1 推荐完成（无需全排序），共展示 %2 篇日记。")
                                   .arg(topKSpin_->value())
                                   .arg(list.size()));
}

void DiaryMainWindow::onSearchDestination() {
    std::string dest = destSearchInput_->text().trimmed().toStdString();
    if (dest.empty()) {
        onRefreshRecommend();
        return;
    }
    auto mode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    auto list = diaryService_.searchByDestination(dest, mode);
    populateDiaryTable(list);
    searchStatsLabel_->setText(QString("目的地【%1】倒排桶查询完成，命中 %2 篇日记。")
                                   .arg(QString::fromStdString(dest))
                                   .arg(list.size()));
}

void DiaryMainWindow::onExactTitleSearch() {
    std::string title = exactTitleInput_->text().trimmed().toStdString();
    if (title.empty()) return;
    auto algo = (exactAlgoCombo_->currentIndex() == 0) ? ExactIndexAlgo::HashTable : ExactIndexAlgo::SkipList;
    const DiaryEntry* found = diaryService_.findByExactTitle(title, algo);
    if (found == nullptr) {
        populateDiaryTable({});
        searchStatsLabel_->setText("未精确匹配到该标题（请检查完整日记名称）。");
        return;
    }
    populateDiaryTable({*found});
    selectedDiaryId_ = found->id;
    showDiaryDetail(*found);
    searchStatsLabel_->setText(QString("精确标题查询命中（算法：%1）。").arg(exactAlgoCombo_->currentText()));
}

void DiaryMainWindow::onFullTextSearch() {
    std::string query = fullTextInput_->text().trimmed().toStdString();
    if (query.empty()) {
        onRefreshRecommend();
        return;
    }
    auto algo = static_cast<FullTextAlgo>(fullTextAlgoCombo_->currentIndex());
    auto sortMode = static_cast<DiarySortMode>(sortModeCombo_->currentIndex());
    double elapsedMs = 0.0;
    auto list = diaryService_.fullTextSearch(query, algo, sortMode, &elapsedMs);
    populateDiaryTable(list);
    searchStatsLabel_->setText(QString("全文检索完成 | 算法：%1 | 命中 %2 篇 | 耗时 %3 ms")
                                   .arg(fullTextAlgoCombo_->currentText())
                                   .arg(list.size())
                                   .arg(QString::number(elapsedMs, 'f', 4)));
}

void DiaryMainWindow::onDiarySelected(int row, int) {
    if (row < 0 || row >= static_cast<int>(currentDisplayed_.size())) return;
    int id = currentDisplayed_[static_cast<size_t>(row)].id;
    diaryService_.recordView(id);
    if (const DiaryEntry* updated = diaryService_.getById(id)) {
        selectedDiaryId_ = id;
        currentDisplayed_[static_cast<size_t>(row)] = *updated;
        diaryTable_->item(row, 4)->setText(QString::number(updated->views));
        showDiaryDetail(*updated);
        saveRepository();
    }
}

void DiaryMainWindow::onSubmitRating() {
    if (selectedDiaryId_ < 0) {
        QMessageBox::information(this, "提示", "请先在左侧选择一篇旅游日记。");
        return;
    }
    const double score = rateSpin_->value();
    const QString commentText = commentInput_ ? commentInput_->text().trimmed() : QString();
    bool ok = false;
    if (!commentText.isEmpty()) {
        DiaryComment c;
        c.author = userCombo_->currentText().section(' ', 0, 0).toStdString();
        c.rating = score;
        c.content = commentText.toStdString();
        c.source = "本站用户真实点评";
        c.date = QDate::currentDate().toString("yyyy-MM-dd").toStdString();
        ok = diaryService_.addComment(selectedDiaryId_, std::move(c));
        commentInput_->clear();
    } else {
        ok = diaryService_.rateDiary(selectedDiaryId_, score);
    }
    if (ok) {
        if (const DiaryEntry* updated = diaryService_.getById(selectedDiaryId_)) {
            showDiaryDetail(*updated);
            saveRepository();
            onRefreshRecommend();
            QMessageBox::information(this, "评价已发布",
                                     QString("已提交 %1 分评价！当前均分：%2").arg(score).arg(updated->averageRating(), 0, 'f', 2));
        }
    }
}

void DiaryMainWindow::onAddImage() {
    QString path = QFileDialog::getOpenFileName(this, "选择旅游照片", "", "Images (*.png *.jpg *.jpeg *.bmp)");
    if (!path.isEmpty()) {
        pendingImages_.push_back(path.toStdString());
        mediaList_->addItem("📷 " + path);
    }
}

void DiaryMainWindow::onAddVideo() {
    QString path = QFileDialog::getOpenFileName(this, "选择旅游视频", "", "Videos (*.mp4 *.avi *.mov *.mkv)");
    if (!path.isEmpty()) {
        pendingVideos_.push_back(path.toStdString());
        mediaList_->addItem("🎬 " + path);
    }
}

void DiaryMainWindow::onPreviewCompression() {
    std::string content = writeContentEdit_->toPlainText().toStdString();
    if (content.empty()) {
        QMessageBox::warning(this, "提示", "请先输入日记正文再测试压缩效果。");
        return;
    }
    auto h = core::benchmarkCompression(content, CompressionAlgo::Huffman);
    auto l = core::benchmarkCompression(content, CompressionAlgo::LZ77);
    QString report = QString(
        "原文大小：%1 字节\n"
        "• Huffman 编码：压缩后 %2 字节（压缩比 %3%），编码 %4 ms / 解码 %5 ms，无损校验：%6\n"
        "• LZ77 滑动窗口：压缩后 %7 字节（压缩比 %8%），编码 %9 ms / 解码 %10 ms，无损校验：%11"
    )
        .arg(h.originalBytes)
        .arg(h.compressedBytes).arg(h.ratio() * 100.0, 0, 'f', 1).arg(h.encodeMs, 0, 'f', 3).arg(h.decodeMs, 0, 'f', 3)
        .arg(h.losslessVerified ? "通过" : "失败")
        .arg(l.compressedBytes).arg(l.ratio() * 100.0, 0, 'f', 1).arg(l.encodeMs, 0, 'f', 3).arg(l.decodeMs, 0, 'f', 3)
        .arg(l.losslessVerified ? "通过" : "失败");
    compressionPreviewLabel_->setText(report);
}

void DiaryMainWindow::onPublishDiary() {
    std::string title = writeTitleInput_->text().trimmed().toStdString();
    std::string dest = writeDestInput_->text().trimmed().toStdString();
    std::string content = writeContentEdit_->toPlainText().trimmed().toStdString();
    if (title.empty() || dest.empty() || content.empty()) {
        QMessageBox::warning(this, "字段不完整", "请填写日记标题、目的地和正文内容。");
        return;
    }

    DiaryEntry e;
    e.title = title;
    e.destination = dest;
    e.authorName = userCombo_->currentText().section(' ', 0, 0).toStdString();
    e.authorId = e.authorName;
    e.tags = splitTags(writeTagsInput_->text());
    e.content = content;
    e.imagePaths = pendingImages_;
    e.videoPaths = pendingVideos_;
    e.views = 1;
    e.compressionAlgo = (compressAlgoCombo_->currentIndex() == 0) ? CompressionAlgo::Huffman : CompressionAlgo::LZ77;

    int newId = diaryService_.addDiary(std::move(e));
    saveRepository();

    writeTitleInput_->clear();
    writeDestInput_->clear();
    writeTagsInput_->clear();
    writeContentEdit_->clear();
    mediaList_->clear();
    pendingImages_.clear();
    pendingVideos_.clear();

    refreshAigcDiarySelector();
    onRefreshRecommend();
    QMessageBox::information(this, "发布成功",
                             QString("日记 #%1 已通过 %2 无损压缩并保存到 %3！")
                                 .arg(newId)
                                 .arg(compressAlgoCombo_->currentText())
                                 .arg(QString::fromStdString(storagePath_)));
}

void DiaryMainWindow::refreshAigcDiarySelector() {
    aigcDiaryCombo_->clear();
    auto all = diaryService_.getAllDiaries();
    for (const auto& e : all) {
        aigcDiaryCombo_->addItem(QString("#%1 [%2] %3")
                                     .arg(e.id)
                                     .arg(QString::fromStdString(e.destination))
                                     .arg(QString::fromStdString(e.title)),
                                 e.id);
    }
}

void DiaryMainWindow::syncAigcConfigFromSaved() {
    if (!aigcProviderCombo_ || !aigcModelCombo_ || !aigcApiKeyInput_ || !aigcBaseUrlInput_) return;
    const auto saved = aigc::AigcAnimator::loadDefaultConfig();
    if (saved.apiKey.empty()) {
        return;
    }
    const QSignalBlocker b1(aigcProviderCombo_);
    const QSignalBlocker b2(aigcApiKeyInput_);
    const QSignalBlocker b3(aigcBaseUrlInput_);

    AigcProvider targetProv = saved.provider;
    QString reason;
    aigc::LlmClient::detectAigcProvider(QString::fromStdString(saved.apiKey),
                                        QString::fromStdString(saved.apiBaseUrl),
                                        &targetProv, &reason);

    const int idx = aigcProviderCombo_->findData(static_cast<int>(targetProv));
    if (idx >= 0) aigcProviderCombo_->setCurrentIndex(idx);

    aigcModelCombo_->clear();
    aigcModelCombo_->addItems(aigc::LlmClient::presetAigcModels(targetProv));
    if (!saved.modelName.empty()) {
        const QString m = QString::fromStdString(saved.modelName);
        if (aigcModelCombo_->findText(m) < 0) aigcModelCombo_->insertItem(0, m);
        aigcModelCombo_->setCurrentText(m);
    }
    aigcApiKeyInput_->setText(QString::fromStdString(saved.apiKey));
    if (!saved.apiBaseUrl.empty()) {
        aigcBaseUrlInput_->setText(QString::fromStdString(saved.apiBaseUrl));
    }
    if (aigcDetectBadge_) {
        aigcDetectBadge_->setText(
            QString("✦ 已自动同步：%1").arg(aigc::LlmClient::aigcProviderDisplayName(targetProv)));
        aigcDetectBadge_->setStyleSheet(
            "background:#ecfdf5; color:#047857; border:1px solid #6ee7b7; padding:4px 11px;"
            "border-radius:11px; font-size:11.5px; font-weight:700;");
    }
}

void DiaryMainWindow::runAigcDemo() {
    if (mainTabs_) mainTabs_->setCurrentIndex(2);
    // 演示模式下若未填付费 Key，使用免 Key 实时扩散生图展示清晰 AI 实图
    if (aigcApiKeyInput_ && aigcApiKeyInput_->text().trimmed().isEmpty()) {
        const int idx = aigcProviderCombo_->findData(static_cast<int>(AigcProvider::PollinationsFreeAI));
        if (idx >= 0) aigcProviderCombo_->setCurrentIndex(idx);
    }
    for (int i = 0; i < aigcDiaryCombo_->count(); ++i) {
        if (aigcDiaryCombo_->itemData(i).toInt() == 2) {
            aigcDiaryCombo_->setCurrentIndex(i);
            break;
        }
    }
    onGenerateAigc();
}

void DiaryMainWindow::onGenerateAigc() {
    if (aigcDiaryCombo_->count() == 0) return;
    int diaryId = aigcDiaryCombo_->currentData().toInt();
    const DiaryEntry* diary = diaryService_.getById(diaryId);
    if (!diary) return;

    auto cfg = aigc::AigcAnimator::loadDefaultConfig();
    cfg.provider = static_cast<AigcProvider>(aigcProviderCombo_->currentData().toInt());
    if (aigcBaseUrlInput_ && !aigcBaseUrlInput_->text().trimmed().isEmpty()) {
        cfg.apiBaseUrl = aigcBaseUrlInput_->text().trimmed().toStdString();
    }
    if (aigcModelCombo_ && !aigcModelCombo_->currentText().trimmed().isEmpty()) {
        cfg.modelName = aigcModelCombo_->currentText().trimmed().toStdString();
    }
    if (!aigcApiKeyInput_->text().trimmed().isEmpty()) {
        cfg.apiKey = aigcApiKeyInput_->text().trimmed().toStdString();
    }

    if (cfg.provider != AigcProvider::PollinationsFreeAI && cfg.apiKey.empty()) {
        aigcProviderLabel_->setText("提示：当前所选大模型未填 API Key，已自动回退到免 Key 实时 AI 生图引擎（Pollinations）生成真实画面...");
        aigcProviderLabel_->setStyleSheet("color:#b45309; font-weight:600;");
        cfg.provider = AigcProvider::PollinationsFreeAI;
    } else {
        aigcProviderLabel_->setStyleSheet("color:#334155; font-weight:600;");
    }

    generateBtn_->setEnabled(false);
    aigcProgressBar_->setVisible(true);
    aigcProgressBar_->setRange(0, 4);
    aigcProgressBar_->setValue(0);

    currentAnimDest_ = diary->destination;
    currentAnimStyle_ = aigcStyleCombo_->currentText().toStdString();
    currentAnim_ = aigc::AigcAnimator::generateAiAnimation(
        *diary, currentAnimStyle_, cfg,
        [this](int cur, int total, const QString& status) {
            aigcProgressBar_->setRange(0, total);
            aigcProgressBar_->setValue(cur);
            aigcProviderLabel_->setText(status);
        });

    generateBtn_->setEnabled(true);
    aigcProgressBar_->setVisible(false);

    if (!currentAnim_.errorMessage.empty() && !currentAnim_.usedRemoteAi) {
        aigcProviderLabel_->setStyleSheet("color:#dc2626; font-weight:700;");
        aigcProviderLabel_->setText(QString("调用诊断：%1").arg(QString::fromStdString(currentAnim_.providerSummary)));
    } else {
        aigcProviderLabel_->setStyleSheet("color:#0f172a; font-weight:600;");
        aigcProviderLabel_->setText(QString("引擎：%1 | 主题：%2")
                                        .arg(QString::fromStdString(currentAnim_.providerSummary))
                                        .arg(QString::fromStdString(currentAnim_.overallTheme)));
    }

    openVideoBtn_->setVisible(currentAnim_.hasRealVideo && !currentAnim_.exportedVideoPath.empty());

    storyboardList_->clear();
    for (const auto& f : currentAnim_.frames) {
        const QString tag = f.generatedByAi ? QStringLiteral("✦ AI实图") : QStringLiteral("📷 本地/渲染");
        storyboardList_->addItem(QString("[%1] %2\n%3")
                                     .arg(tag)
                                     .arg(QString::fromStdString(f.sceneTitle))
                                     .arg(QString::fromStdString(f.narration)));
    }

    if (!currentAnim_.frames.empty()) {
        animFrameIdx_ = 0;
        animFrameProgress_ = 0.25;  // 初始落在镜头平滑展示段，画面清晰饱满
        animPlaying_ = true;
        playPauseBtn_->setEnabled(true);
        playPauseBtn_->setText("暂停播放");
        animTimer_->start();
        onAigcTick();
    }
}

void DiaryMainWindow::onTogglePlayAigc() {
    if (currentAnim_.frames.empty()) return;
    animPlaying_ = !animPlaying_;
    if (animPlaying_) {
        playPauseBtn_->setText("暂停播放");
        animTimer_->start();
    } else {
        playPauseBtn_->setText("继续播放");
        animTimer_->stop();
    }
}

void DiaryMainWindow::onAigcTick() {
    if (currentAnim_.frames.empty()) return;
    const int n = static_cast<int>(currentAnim_.frames.size());
    const auto& frame = currentAnim_.frames[static_cast<size_t>(animFrameIdx_)];
    const auto* nextFrame = (n > 1) ? &currentAnim_.frames[static_cast<size_t>((animFrameIdx_ + 1) % n)] : nullptr;

    QImage img = aigc::AigcAnimator::renderAnimatedFrame(
        frame, nextFrame, currentAnimDest_, currentAnimStyle_, animFrameProgress_, n);
    aigcCanvasLabel_->setPixmap(QPixmap::fromImage(img));
    if (storyboardList_->currentRow() != animFrameIdx_) {
        storyboardList_->setCurrentRow(animFrameIdx_);
    }

    animFrameProgress_ += 0.012;
    if (animFrameProgress_ >= 1.0) {
        animFrameProgress_ = 0.0;
        animFrameIdx_ = (animFrameIdx_ + 1) % n;
    }
}

void DiaryMainWindow::onExportAigc() {
    if (currentAnim_.frames.empty()) {
        QMessageBox::information(this, "提示", "请先生成旅游动画分镜。");
        return;
    }
    std::string outPath = aigc::AigcAnimator::exportAnimation(
        currentAnim_, currentAnimDest_, currentAnimStyle_, "aigc_output/latest_animation");
    if (outPath.empty()) {
        QMessageBox::warning(this, "导出失败", "无法创建输出目录。");
        return;
    }
    QMessageBox::information(this, "导出完成",
                             QString("旅游动画已导出至：\n%1").arg(QString::fromStdString(outPath)));
}

void DiaryMainWindow::onRunBenchmarks() {
    auto rows = services::DiaryService::runPerformanceBenchmarks();
    benchTable_->setRowCount(static_cast<int>(rows.size()));
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const auto& r = rows[static_cast<size_t>(i)];
        benchTable_->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(r.category)));
        benchTable_->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(r.algorithm)));
        benchTable_->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(r.datasetDesc)));
        benchTable_->setItem(i, 3, new QTableWidgetItem(QString::number(r.timeMs, 'f', 4)));
        benchTable_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(r.extraMetric)));
    }
    benchTable_->resizeColumnToContents(0);
    benchTable_->resizeColumnToContents(3);
}

}  // namespace travel::ui
