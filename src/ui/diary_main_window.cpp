#include "ui/diary_main_window.h"

#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPixmap>
#include <QSplitter>
#include <QVBoxLayout>
#include <sstream>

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
    setWindowTitle("个性化旅游系统 · 旅游日记社区 / 无损压缩 / AIGC 动画 (Qt 6 + C++17)");
    resize(1220, 780);

    setStyleSheet(R"(
        QMainWindow { background-color: #f4f7fb; }
        QGroupBox {
            font-weight: bold;
            border: 1px solid #d5deea;
            border-radius: 8px;
            margin-top: 10px;
            padding-top: 10px;
            background: #ffffff;
        }
        QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 6px; color: #1e3a5f; }
        QPushButton {
            background-color: #2563eb;
            color: white;
            border: none;
            border-radius: 6px;
            padding: 6px 14px;
            font-weight: 600;
        }
        QPushButton:hover { background-color: #1d4ed8; }
        QPushButton:pressed { background-color: #1e40af; }
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QTextEdit {
            border: 1px solid #cbd5e1;
            border-radius: 5px;
            padding: 4px 8px;
            background: #ffffff;
        }
        QTableWidget {
            border: 1px solid #d5deea;
            border-radius: 6px;
            background: #ffffff;
            gridline-color: #e2e8f0;
        }
        QHeaderView::section {
            background-color: #eef3fa;
            color: #1e293b;
            font-weight: bold;
            padding: 6px;
            border: none;
            border-bottom: 1px solid #cbd5e1;
        }
        QTabWidget::pane { border: 1px solid #d5deea; background: #f8fafc; border-radius: 6px; }
        QTabBar::tab {
            background: #e2e8f0;
            color: #334155;
            padding: 8px 18px;
            margin-right: 4px;
            border-top-left-radius: 6px;
            border-top-right-radius: 6px;
            font-weight: 600;
        }
        QTabBar::tab:selected { background: #2563eb; color: #ffffff; }
    )");

    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(12, 10, 12, 10);
    rootLayout->setSpacing(8);

    // 顶部多用户状态栏
    auto* topBar = new QHBoxLayout();
    auto* titleLabel = new QLabel("个性化旅游系统 · 成员C模块（日记社区 / 全文检索 / 无损压缩 / AIGC 动画）");
    titleLabel->setStyleSheet("font-size: 16px; font-weight: bold; color: #0f172a;");
    topBar->addWidget(titleLabel);
    topBar->addStretch();

    topBar->addWidget(new QLabel("当前用户:"));
    userCombo_ = new QComboBox();
    userCombo_->addItems({"RobyYoung (u02)", "陈烨翔 (u01)", "林晓晴 (u03)", "周子涵 (u04)", "赵明轩 (u05)"});
    topBar->addWidget(userCombo_);

    topBar->addWidget(new QLabel("个人兴趣:"));
    interestInput_ = new QLineEdit("摄影,校园,历史");
    interestInput_->setFixedWidth(160);
    topBar->addWidget(interestInput_);

    statusBadge_ = new QLabel(QString("已加载 %1 篇压缩日记").arg(diaryService_.count()));
    statusBadge_->setStyleSheet("background:#dbeafe; color:#1e40af; padding:4px 10px; border-radius:10px; font-weight:600;");
    topBar->addWidget(statusBadge_);
    rootLayout->addLayout(topBar);

    auto* tabs = new QTabWidget();
    tabs->addTab(createCommunityTab(), "1. 日记推荐与多算法检索");
    tabs->addTab(createWriteTab(), "2. 撰写日记与无损压缩");
    tabs->addTab(createAigcTab(), "3. AIGC 旅游动画工作室");
    tabs->addTab(createBenchmarkTab(), "4. 算法性能对比实验台");
    rootLayout->addWidget(tabs, 1);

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
    diaryTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    diaryTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    diaryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connect(diaryTable_, &QTableWidget::cellClicked, this, &DiaryMainWindow::onDiarySelected);
    splitter->addWidget(diaryTable_);

    auto* rightPanel = new QWidget();
    auto* rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(6, 0, 0, 0);

    detailBrowser_ = new QTextBrowser();
    detailBrowser_->setPlaceholderText("点击左侧任意旅游日记查看全文、标签与压缩统计...");
    rightLayout->addWidget(detailBrowser_, 1);

    auto* rateBar = new QHBoxLayout();
    rateBar->addWidget(new QLabel("为该日记评分 (1.0 - 5.0):"));
    rateSpin_ = new QDoubleSpinBox();
    rateSpin_->setRange(1.0, 5.0);
    rateSpin_->setSingleStep(0.5);
    rateSpin_->setValue(5.0);
    rateBar->addWidget(rateSpin_);
    auto* rateBtn = new QPushButton("提交评分");
    connect(rateBtn, &QPushButton::clicked, this, &DiaryMainWindow::onSubmitRating);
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

    auto* ctrlRow = new QHBoxLayout();
    ctrlRow->addWidget(new QLabel("选择旅游日记:"));
    aigcDiaryCombo_ = new QComboBox();
    ctrlRow->addWidget(aigcDiaryCombo_, 2);

    ctrlRow->addWidget(new QLabel("视觉风格:"));
    aigcStyleCombo_ = new QComboBox();
    aigcStyleCombo_->addItems({"电影胶片风", "水墨国风", "赛博霓虹风"});
    ctrlRow->addWidget(aigcStyleCombo_);

    ctrlRow->addWidget(new QLabel("可选 API Key:"));
    aigcApiKeyInput_ = new QLineEdit();
    aigcApiKeyInput_->setEchoMode(QLineEdit::Password);
    aigcApiKeyInput_->setPlaceholderText("留空则读取环境变量或启用离线分镜");
    ctrlRow->addWidget(aigcApiKeyInput_, 1);

    auto* genBtn = new QPushButton("生成旅游动画");
    connect(genBtn, &QPushButton::clicked, this, &DiaryMainWindow::onGenerateAigc);
    ctrlRow->addWidget(genBtn);
    layout->addLayout(ctrlRow);

    aigcProviderLabel_ = new QLabel("就绪：选择一篇旅游日记，点击“生成旅游动画”即可根据图文生成分镜并动态播放。");
    aigcProviderLabel_->setStyleSheet("color:#334155; font-weight:600;");
    layout->addWidget(aigcProviderLabel_);

    auto* contentRow = new QHBoxLayout();

    auto* leftCol = new QVBoxLayout();
    aigcCanvasLabel_ = new QLabel("动画预览画布");
    aigcCanvasLabel_->setFixedSize(760, 420);
    aigcCanvasLabel_->setAlignment(Qt::AlignCenter);
    aigcCanvasLabel_->setStyleSheet("background:#0f172a; color:#94a3b8; border-radius:10px; font-size:15px;");
    leftCol->addWidget(aigcCanvasLabel_);

    auto* playRow = new QHBoxLayout();
    playPauseBtn_ = new QPushButton("播放 / 暂停");
    playPauseBtn_->setEnabled(false);
    connect(playPauseBtn_, &QPushButton::clicked, this, &DiaryMainWindow::onTogglePlayAigc);
    auto* exportBtn = new QPushButton("导出动画 (MP4 / 帧序列)");
    connect(exportBtn, &QPushButton::clicked, this, &DiaryMainWindow::onExportAigc);
    playRow->addWidget(playPauseBtn_);
    playRow->addWidget(exportBtn);
    playRow->addStretch();
    leftCol->addLayout(playRow);
    contentRow->addLayout(leftCol);

    auto* rightBox = new QGroupBox("AIGC 分镜脚本");
    auto* rightLayout = new QVBoxLayout(rightBox);
    storyboardList_ = new QListWidget();
    storyboardList_->setWordWrap(true);
    rightLayout->addWidget(storyboardList_);
    contentRow->addWidget(rightBox, 1);

    layout->addLayout(contentRow, 1);

    animTimer_ = new QTimer(this);
    animTimer_->setInterval(40);  // 25 FPS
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
}

void DiaryMainWindow::showDiaryDetail(const DiaryEntry& e) {
    QString tagsHtml;
    for (const auto& t : e.tags) {
        tagsHtml += QString("<span style='background:#e0f2fe;color:#0369a1;padding:2px 6px;border-radius:4px;'>#%1</span> ")
                        .arg(QString::fromStdString(t));
    }
    QString mediaHtml;
    if (!e.imagePaths.empty() || !e.videoPaths.empty()) {
        mediaHtml = "<p><b>多媒体附件：</b><br/>";
        for (const auto& img : e.imagePaths) {
            mediaHtml += QString("📷 图片：%1<br/>").arg(QString::fromStdString(img));
        }
        for (const auto& vid : e.videoPaths) {
            mediaHtml += QString("🎬 视频：%1<br/>").arg(QString::fromStdString(vid));
        }
        mediaHtml += "</p>";
    }

    QString html = QString(
        "<h2>%1</h2>"
        "<p style='color:#475569;'>目的地：<b>%2</b> | 作者：<b>%3</b> | 热度(浏览量)：<b>%4</b> | 评分：<b>%5</b> (%6人)</p>"
        "<p>%7</p>"
        "<hr/>"
        "<p style='line-height:1.7;font-size:14px;'>%8</p>"
        "%9"
        "<hr/>"
        "<p style='color:#64748b;font-size:12px;'>无损压缩存储：%10 | 原文 %11 字节 → 压缩后 %12 字节 (压缩比 %13%)</p>"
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
        .arg(QString::number(e.compressionRatio() * 100.0, 'f', 1));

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
    double score = rateSpin_->value();
    if (diaryService_.rateDiary(selectedDiaryId_, score)) {
        if (const DiaryEntry* updated = diaryService_.getById(selectedDiaryId_)) {
            showDiaryDetail(*updated);
            saveRepository();
            onRefreshRecommend();
            QMessageBox::information(this, "评分成功",
                                     QString("已提交 %1 分！当前均分：%2").arg(score).arg(updated->averageRating(), 0, 'f', 2));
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

void DiaryMainWindow::onGenerateAigc() {
    if (aigcDiaryCombo_->count() == 0) return;
    int diaryId = aigcDiaryCombo_->currentData().toInt();
    const DiaryEntry* diary = diaryService_.getById(diaryId);
    if (!diary) return;

    auto cfg = aigc::AigcAnimator::loadDefaultConfig();
    if (!aigcApiKeyInput_->text().trimmed().isEmpty()) {
        cfg.apiKey = aigcApiKeyInput_->text().trimmed().toStdString();
    }

    currentAnimDest_ = diary->destination;
    currentAnimStyle_ = aigcStyleCombo_->currentText().toStdString();
    currentAnim_ = aigc::AigcAnimator::generateStoryboard(*diary, currentAnimStyle_, cfg);

    aigcProviderLabel_->setText(QString("生成引擎：%1 | 主题：%2 | 分镜数：%3 幕")
                                    .arg(QString::fromStdString(currentAnim_.providerSummary))
                                    .arg(QString::fromStdString(currentAnim_.overallTheme))
                                    .arg(currentAnim_.frames.size()));

    storyboardList_->clear();
    for (const auto& f : currentAnim_.frames) {
        storyboardList_->addItem(QString("【%1】\n%2")
                                     .arg(QString::fromStdString(f.sceneTitle))
                                     .arg(QString::fromStdString(f.narration)));
    }

    if (!currentAnim_.frames.empty()) {
        animFrameIdx_ = 0;
        animFrameProgress_ = 0.0;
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
    const auto& frame = currentAnim_.frames[static_cast<size_t>(animFrameIdx_)];
    QImage img = aigc::AigcAnimator::renderFrame(frame, currentAnimDest_, currentAnimStyle_, animFrameProgress_);
    aigcCanvasLabel_->setPixmap(QPixmap::fromImage(img));
    storyboardList_->setCurrentRow(animFrameIdx_);

    animFrameProgress_ += 0.018;
    if (animFrameProgress_ >= 1.0) {
        animFrameProgress_ = 0.0;
        animFrameIdx_ = (animFrameIdx_ + 1) % static_cast<int>(currentAnim_.frames.size());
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
