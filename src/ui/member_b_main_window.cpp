// src/ui/member_b_main_window.cpp
// 成员 B：推荐 / 查询 / 周边 / 多用户 四个 Tab 的界面实现
//
// 设计原则：界面只负责「取参数 -> 调后端 -> 展示结果」，不在这里写任何
// 排序、检索、最短路逻辑，课程考核的算法全部位于 src/core 与 src/services。
#include "member_b_main_window.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QDir>
#include <QFileInfo>

#include <string>

#include "common/poi_types.h"
#include "storage/user_store.h"

namespace travel::ui {

namespace {

// 与 tests/test_member_b.cpp 一致的数据定位策略：
// 从仓库根、build 目录、build/bin 启动都能找到 data/ 下的文件
QString locate(const QString& relative) {
    const QString prefixes[] = {QStringLiteral(""), QStringLiteral("../"),
                                QStringLiteral("../../"),
                                QStringLiteral("D:/travel_system/travel_system/")};
    for (const QString& prefix : prefixes) {
        const QString path = prefix + relative;
        if (QFileInfo::exists(path)) return path;
    }
    return QString();
}

QString toQt(const std::string& s) { return QString::fromStdString(s); }

std::string toStd(const QString& s) { return s.trimmed().toStdString(); }

void setReadOnlyTable(QTableWidget* table, const QStringList& headers) {
    table->setColumnCount(headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(32);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
}

void put(QTableWidget* table, int row, int col, const QString& text) {
    table->setItem(row, col, new QTableWidgetItem(text));
}

}  // namespace

MemberBMainWindow::MemberBMainWindow(QWidget* parent) : QMainWindow(parent) {
    loadBackendData();
    setupUi();
    refreshUserTable();
    refreshUserBadge();
    refreshNearbyPoiList();
    if (catalogReady_) {
        onRecommend();
    }
}

// ---------------------------------------------------------------------------
// 数据装载：真实景点目录（459 条） + 多用户 CSV
// ---------------------------------------------------------------------------
QString MemberBMainWindow::resolveDataPath(const QString& relative) const {
    return locate(relative);
}

void MemberBMainWindow::loadBackendData() {
    catalogPath_ = resolveDataPath(QStringLiteral("data/raw/attractions.csv"));
    usersPath_ = resolveDataPath(QStringLiteral("data/users/users.csv"));

    if (!catalogPath_.isEmpty()) {
        ts::CatalogStats stats;
        if (catalog_.load(catalogPath_.toStdString(), &stats)) {
            catalogReady_ = true;
            recommend_.setCandidates(catalog_.candidates());
            queryEngine_.build(catalog_.candidates());
        }
    }

    if (!usersPath_.isEmpty()) {
        std::string error;
        ts::loadUsers(&users_, usersPath_.toStdString(), &error);
    }
}

// ---------------------------------------------------------------------------
// 总体布局
// ---------------------------------------------------------------------------
void MemberBMainWindow::setupUi() {
    setWindowTitle(QStringLiteral("个性化旅游系统 · 景点推荐与周边服务"));
    resize(1280, 820);

    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(16, 12, 16, 12);
    root->setSpacing(10);

    auto* topBar = new QHBoxLayout();
    auto* title = new QLabel(QStringLiteral("景点推荐、多关键字检索与周边服务"));
    title->setStyleSheet(QStringLiteral("font-size:18px; font-weight:800; color:#0f172a;"));
    topBar->addWidget(title);
    topBar->addStretch();

    const QString catalogText = catalogReady_
        ? QStringLiteral("真实景点库 · %1 条").arg(catalog_.size())
        : QStringLiteral("景点目录未载入");
    auto* catalogLabel = new QLabel(catalogText);
    catalogLabel->setStyleSheet(QStringLiteral(
        "background:#dbeafe; color:#1d4ed8; padding:5px 12px; border-radius:12px; font-weight:700; font-size:12px;"));
    topBar->addWidget(catalogLabel);

    userBadge_ = new QLabel();
    topBar->addWidget(userBadge_);
    root->addLayout(topBar);

    tabs_ = new QTabWidget(central);
    tabs_->addTab(createRecommendTab(), QStringLiteral("① Top-K 推荐"));
    tabs_->addTab(createQueryTab(), QStringLiteral("② 多关键字查询"));
    tabs_->addTab(createNearbyTab(), QStringLiteral("③ 周边设施查询"));
    tabs_->addTab(createUserTab(), QStringLiteral("④ 多用户与兴趣画像"));
    root->addWidget(tabs_, 1);

    setCentralWidget(central);
}

// ---------------------------------------------------------------------------
// Tab 1：Top-K 推荐
// ---------------------------------------------------------------------------
QWidget* MemberBMainWindow::createRecommendTab() {
    auto* page = new QWidget();
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    auto* left = new QGroupBox(QStringLiteral("推荐参数"));
    left->setFixedWidth(330);
    auto* form = new QFormLayout(left);
    form->setLabelAlignment(Qt::AlignLeft);
    form->setSpacing(8);

    recommendInterestInput_ = new QLineEdit(QStringLiteral("山,湖泊"));
    recommendInterestInput_->setToolTip(
        QStringLiteral("兴趣标签，用逗号或空格分隔；留空则只看评分与热度"));
    form->addRow(QStringLiteral("兴趣标签"), recommendInterestInput_);

    recommendKSpin_ = new QSpinBox();
    recommendKSpin_->setRange(1, 50);
    recommendKSpin_->setValue(10);
    form->addRow(QStringLiteral("推荐个数 K"), recommendKSpin_);

    recommendAlgoCombo_ = new QComboBox();
    recommendAlgoCombo_->addItem(QStringLiteral("最小堆局部排序 O(N log K)"),
                                 static_cast<int>(ts::RecommendAlgo::MinHeapTopK));
    recommendAlgoCombo_->addItem(QStringLiteral("快速排序全排序 O(N log N)"),
                                 static_cast<int>(ts::RecommendAlgo::QuickSortAll));
    recommendAlgoCombo_->addItem(QStringLiteral("归并排序全排序 O(N log N)"),
                                 static_cast<int>(ts::RecommendAlgo::MergeSortAll));
    form->addRow(QStringLiteral("取 Top-K 算法"), recommendAlgoCombo_);

    auto* buttons = new QHBoxLayout();
    auto* recBtn = new QPushButton(QStringLiteral("生成推荐"));
    auto* heatBtn = new QPushButton(QStringLiteral("热度 +100"));
    heatBtn->setProperty("role", QStringLiteral("accent"));
    buttons->addWidget(recBtn);
    buttons->addWidget(heatBtn);
    form->addRow(buttons);

    auto* favBtn = new QPushButton(QStringLiteral("收藏 / 取消收藏选中景点"));
    favBtn->setProperty("role", QStringLiteral("secondary"));
    form->addRow(favBtn);

    // 快捷场景胶囊（高德“猜你想去”风格）
    auto* quickLabel = new QLabel(QStringLiteral("快捷兴趣场景："));
    quickLabel->setStyleSheet(QStringLiteral("color:#334155; font-weight:700; margin-top:4px;"));
    form->addRow(quickLabel);

    auto* pillRow1 = new QHBoxLayout();
    auto* pillRow2 = new QHBoxLayout();
    auto addPill = [&](QHBoxLayout* row, const QString& label, const QString& tags) {
        auto* p = new QPushButton(label);
        p->setProperty("role", QStringLiteral("secondary"));
        p->setCursor(Qt::PointingHandCursor);
        connect(p, &QPushButton::clicked, this, [this, tags]() {
            recommendInterestInput_->setText(tags);
            onRecommend();
        });
        row->addWidget(p);
    };
    addPill(pillRow1, QStringLiteral("山水风光"), QStringLiteral("山,湖泊"));
    addPill(pillRow1, QStringLiteral("历史古迹"), QStringLiteral("古迹,历史,博物馆"));
    addPill(pillRow2, QStringLiteral("公园休闲"), QStringLiteral("公园,植物园"));
    addPill(pillRow2, QStringLiteral("全网热门"), QStringLiteral(""));
    form->addRow(pillRow1);
    form->addRow(pillRow2);

    recommendStatsLabel_ = new QLabel(QStringLiteral("等待查询"));
    recommendStatsLabel_->setWordWrap(true);
    recommendStatsLabel_->setStyleSheet(QStringLiteral(
        "background:#f8fafc; border:1px solid #e2e8f0; border-radius:8px; padding:8px;"
        "color:#334155; font-size:12px;"));
    form->addRow(recommendStatsLabel_);

    layout->addWidget(left);

    auto* rightPanel = new QWidget();
    auto* rightVBox = new QVBoxLayout(rightPanel);
    rightVBox->setContentsMargins(0, 0, 0, 0);
    rightVBox->setSpacing(10);

    // 顶部高德风格「选中地点详情卡」
    auto* spotCard = new QFrame(rightPanel);
    spotCard->setObjectName(QStringLiteral("SpotDetailCard"));
    spotCard->setStyleSheet(QStringLiteral(
        "QFrame#SpotDetailCard { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #1e3a8a, stop:1 #2563eb);"
        "border-radius:12px; border:none; }"));
    auto* spotLayout = new QHBoxLayout(spotCard);
    spotLayout->setContentsMargins(20, 14, 20, 14);
    spotLayout->setSpacing(16);

    auto* spotInfoCol = new QVBoxLayout();
    spotInfoCol->setSpacing(4);
    spotCardTitle_ = new QLabel(QStringLiteral("精选目的地详情"), spotCard);
    spotCardTitle_->setStyleSheet(QStringLiteral("color:#ffffff; font-size:18px; font-weight:800; border:none; background:transparent;"));
    spotCardMeta_ = new QLabel(QStringLiteral("点击下方排行榜任意景点，查看评分、热度与归属地区"), spotCard);
    spotCardMeta_->setStyleSheet(QStringLiteral("color:#dbeafe; font-size:12px; border:none; background:transparent;"));
    spotInfoCol->addWidget(spotCardTitle_);
    spotInfoCol->addWidget(spotCardMeta_);
    spotLayout->addLayout(spotInfoCol, 1);

    spotCardRating_ = new QLabel(QStringLiteral("★ --"), spotCard);
    spotCardRating_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.18); color:#fef08a; padding:6px 14px;"
        "border-radius:10px; font-size:16px; font-weight:800; border:none;"));
    spotCardHeat_ = new QLabel(QStringLiteral("热度 --"), spotCard);
    spotCardHeat_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.18); color:#ffffff; padding:6px 14px;"
        "border-radius:10px; font-size:14px; font-weight:700; border:none;"));
    spotLayout->addWidget(spotCardRating_);
    spotLayout->addWidget(spotCardHeat_);
    rightVBox->addWidget(spotCard);

    auto* right = new QGroupBox(QStringLiteral("个性化推荐排行榜"));
    auto* rightLayout = new QVBoxLayout(right);
    recommendTable_ = new QTableWidget(0, 7);
    setReadOnlyTable(recommendTable_,
                     {QStringLiteral("排名"), QStringLiteral("名称"), QStringLiteral("类别"),
                      QStringLiteral("地区"), QStringLiteral("得分"), QStringLiteral("评分"),
                      QStringLiteral("热度")});
    rightLayout->addWidget(recommendTable_);
    rightVBox->addWidget(right, 1);
    layout->addWidget(rightPanel, 1);

    connect(recBtn, &QPushButton::clicked, this, &MemberBMainWindow::onRecommend);
    connect(heatBtn, &QPushButton::clicked, this, &MemberBMainWindow::onBumpHeat);
    connect(favBtn, &QPushButton::clicked, this, &MemberBMainWindow::onToggleFavorite);
    connect(recommendTable_, &QTableWidget::cellClicked, this,
            &MemberBMainWindow::onRecommendRowClicked);

    return page;
}

ts::UserInterest MemberBMainWindow::currentInterest() const {
    ts::UserInterest interest;
    QString raw = recommendInterestInput_ != nullptr ? recommendInterestInput_->text()
                                                     : QString();
    raw.replace(QStringLiteral("，"), QStringLiteral(","));
    raw.replace(QStringLiteral(" "), QStringLiteral(","));
    for (const QString& part : raw.split(QChar::fromLatin1(','), Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) interest.tags.pushBack(trimmed.toStdString());
    }
    // 未登录时用输入框；登录后以用户画像为准（输入框内容会同步到画像）
    if (currentUserId_ > 0) {
        const ts::UserRecord* record = users_.findByUid(currentUserId_);
        if (record != nullptr && !record->interestTags.empty()) {
            ts::UserInterest saved;
            saved.tags = record->interestTags;
            return saved;
        }
    }
    return interest;
}

void MemberBMainWindow::fillRecommendTable(const ts::ArrayList<ts::RecommendItem>& items) {
    recommendTable_->setRowCount(0);
    recommendUids_.clear();
    for (int i = 0; i < items.size(); ++i) {
        const ts::RecommendItem& item = items[i];
        const int row = recommendTable_->rowCount();
        recommendTable_->insertRow(row);
        put(recommendTable_, row, 0, QString::number(item.rank));
        put(recommendTable_, row, 1, toQt(item.name));
        put(recommendTable_, row, 2, toQt(item.category));
        put(recommendTable_, row, 3, toQt(item.region));
        put(recommendTable_, row, 4, QString::number(item.score, 'f', 4));
        put(recommendTable_, row, 5, QString::number(item.rating, 'f', 2));
        put(recommendTable_, row, 6, QString::number(item.heat, 'f', 0));
        recommendUids_.append(item.uid);
    }
    if (recommendTable_->rowCount() > 0) {
        recommendTable_->selectRow(0);
        updateSpotlightCard(0);
    }
}

void MemberBMainWindow::updateSpotlightCard(int row) {
    if (!spotCardTitle_ || row < 0 || row >= recommendTable_->rowCount()) return;
    const QString name = recommendTable_->item(row, 1)->text();
    const QString cat = recommendTable_->item(row, 2)->text();
    const QString region = recommendTable_->item(row, 3)->text();
    const QString score = recommendTable_->item(row, 4)->text();
    const QString rating = recommendTable_->item(row, 5)->text();
    const QString heat = recommendTable_->item(row, 6)->text();

    spotCardTitle_->setText(QStringLiteral("#%1  %2").arg(row + 1).arg(name));
    spotCardMeta_->setText(QStringLiteral("类别：%1   ·   地区：%2   ·   综合推荐分：%3").arg(cat, region, score));
    spotCardRating_->setText(QStringLiteral("★ %1").arg(rating));
    spotCardHeat_->setText(QStringLiteral("热度 %1").arg(heat));
}

void MemberBMainWindow::onRecommend() {
    if (!catalogReady_) {
        setRecommendStatus(QStringLiteral("景点目录未载入，无法推荐"));
        return;
    }
    const int k = recommendKSpin_->value();
    const ts::RecommendAlgo algo =
        static_cast<ts::RecommendAlgo>(recommendAlgoCombo_->currentData().toInt());
    const ts::UserInterest interest = currentInterest();

    ts::AlgoStats stats;
    const ts::ArrayList<ts::RecommendItem> items = recommend_.recommend(k, interest, algo, &stats);

    fillRecommendTable(items);

    // 一次性把候选集装进「索引堆」，随后的热度/评分变化只需 O(log N) 调整，
    // 不必重排全表 —— 这正是课程要求的「推荐结果随数据变化动态变化」。
    recommend_.rebuildIndex(interest);

    QString text = QStringLiteral("算法：%1\n候选 %2 条，比较 %3 次，耗时 %4 μs\n"
                                  "索引堆已就绪，规模 %5 项（供动态更新使用）")
                       .arg(QString::fromUtf8(ts::recommendAlgoName(algo)))
                       .arg(stats.candidates)
                       .arg(stats.compared)
                       .arg(stats.micros, 0, 'f', 1)
                       .arg(recommend_.indexSize());
    if (recommend_.crossCheckTopK(k, interest) == 0) {
        text += QStringLiteral("\n三种算法结果一致（crossCheck = 0）");
    } else {
        text += QStringLiteral("\n警告：三种算法结果不一致");
    }
    setRecommendStatus(text);
    if (currentUserId_ > 0 && !recommendUids_.isEmpty()) {
        users_.recordVisit(currentUserId_, recommendUids_.first());
        refreshUserTable();
    }
}

void MemberBMainWindow::onBumpHeat() {
    const int row = recommendTable_->currentRow();
    if (row < 0 || row >= recommendUids_.size()) {
        setRecommendStatus(QStringLiteral("请先在结果表中选中一行"));
        return;
    }
    const int uid = recommendUids_[row];
    if (!recommend_.bumpHeat(uid, 100.0)) {
        setRecommendStatus(QStringLiteral("动态更新失败：uid 不存在"));
        return;
    }
    // 动态场景直接走索引堆，不重扫候选集
    const ts::ArrayList<ts::RecommendItem> items =
        recommend_.recommendFromIndex(recommendKSpin_->value());
    fillRecommendTable(items);

    double newHeat = 0.0;
    for (int i = 0; i < items.size(); ++i) {
        if (items[i].uid == uid) { newHeat = items[i].heat; break; }
    }
    setRecommendStatus(QStringLiteral("已对 uid=%1 热度 +100（%2 → %3），"
                                      "走索引堆 O(log N) 更新，未重扫 / 未重排候选集；"
                                      "索引规模 %4 项，结果直接取堆顶 K 项")
                           .arg(uid)
                           .arg(newHeat - 100.0, 0, 'f', 0)
                           .arg(newHeat, 0, 'f', 0)
                           .arg(recommend_.indexSize()));
}

void MemberBMainWindow::onToggleFavorite() {
    const int row = recommendTable_->currentRow();
    if (currentUserId_ <= 0) {
        setRecommendStatus(QStringLiteral("请先在「④ 多用户」页登录，再收藏"));
        return;
    }
    if (row < 0 || row >= recommendUids_.size()) {
        setRecommendStatus(QStringLiteral("请先在结果表中选中一行"));
        return;
    }
    const int uid = recommendUids_[row];
    if (users_.isFavorite(currentUserId_, uid)) {
        users_.removeFavorite(currentUserId_, uid);
        setRecommendStatus(QStringLiteral("已取消收藏 uid=%1").arg(uid));
    } else {
        users_.addFavorite(currentUserId_, uid);
        setRecommendStatus(QStringLiteral("已收藏 uid=%1").arg(uid));
    }
    refreshUserTable();
}

void MemberBMainWindow::onRecommendRowClicked(int row, int col) {
    Q_UNUSED(col);
    updateSpotlightCard(row);
    if (row < 0 || row >= recommendUids_.size() || currentUserId_ <= 0) return;
    users_.recordVisit(currentUserId_, recommendUids_[row]);
    refreshUserTable();
}

void MemberBMainWindow::setRecommendStatus(const QString& text) {
    if (recommendStatsLabel_ != nullptr) recommendStatsLabel_->setText(text);
}

// ---------------------------------------------------------------------------
// Tab 2：多关键字查询
// ---------------------------------------------------------------------------
QWidget* MemberBMainWindow::createQueryTab() {
    auto* page = new QWidget();
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    auto* left = new QGroupBox(QStringLiteral("查询条件"));
    left->setFixedWidth(340);
    auto* form = new QFormLayout(left);
    form->setSpacing(8);

    queryKeywordInput_ = new QLineEdit(QStringLiteral("山"));
    queryKeywordInput_->setToolTip(QStringLiteral("多个关键字用空格分隔，彼此是「与」关系"));
    form->addRow(QStringLiteral("关键字"), queryKeywordInput_);

    queryCategoryCombo_ = new QComboBox();
    queryCategoryCombo_->setEditable(true);
    queryCategoryCombo_->addItem(QStringLiteral(""));
    if (catalogReady_) {
        const ts::ArrayList<std::pair<std::string, int>> top = queryEngine_.categoryTopK(24);
        for (int i = 0; i < top.size(); ++i) {
            queryCategoryCombo_->addItem(toQt(top[i].first),
                                         QString::number(top[i].second));
        }
    }
    form->addRow(QStringLiteral("类别（二次筛选）"), queryCategoryCombo_);

    queryRegionInput_ = new QLineEdit();
    queryRegionInput_->setPlaceholderText(QStringLiteral("如：浙江"));
    form->addRow(QStringLiteral("地区"), queryRegionInput_);

    queryTagInput_ = new QLineEdit();
    queryTagInput_->setPlaceholderText(QStringLiteral("如：5A"));
    form->addRow(QStringLiteral("标签"), queryTagInput_);

    queryMinRatingSpin_ = new QDoubleSpinBox();
    queryMinRatingSpin_->setRange(0.0, 5.0);
    queryMinRatingSpin_->setSingleStep(0.1);
    queryMinRatingSpin_->setValue(0.0);
    form->addRow(QStringLiteral("最低评分"), queryMinRatingSpin_);

    queryMaxTicketSpin_ = new QDoubleSpinBox();
    queryMaxTicketSpin_->setRange(-1.0, 9999.0);
    queryMaxTicketSpin_->setDecimals(0);
    queryMaxTicketSpin_->setValue(-1.0);
    queryMaxTicketSpin_->setSpecialValueText(QStringLiteral("不限"));
    form->addRow(QStringLiteral("最高票价"), queryMaxTicketSpin_);

    queryRequireHoursCheck_ = new QCheckBox(QStringLiteral("只保留有开放时间的"));
    form->addRow(queryRequireHoursCheck_);

    queryLimitSpin_ = new QSpinBox();
    queryLimitSpin_->setRange(0, 500);
    queryLimitSpin_->setValue(30);
    queryLimitSpin_->setSpecialValueText(QStringLiteral("不限制"));
    form->addRow(QStringLiteral("返回上限"), queryLimitSpin_);

    queryModeCombo_ = new QComboBox();
    queryModeCombo_->addItem(QStringLiteral("索引查询（Trie + 倒排）"),
                             static_cast<int>(ts::QueryMode::Indexed));
    queryModeCombo_->addItem(QStringLiteral("线性扫描（对照组）"),
                             static_cast<int>(ts::QueryMode::LinearScan));
    form->addRow(QStringLiteral("查询模式"), queryModeCombo_);

    auto* queryBtn = new QPushButton(QStringLiteral("执行查询"));
    form->addRow(queryBtn);

    queryStatsLabel_ = new QLabel(QStringLiteral("等待查询"));
    queryStatsLabel_->setWordWrap(true);
    queryStatsLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:11px;"));
    form->addRow(queryStatsLabel_);

    auto* autoBox = new QGroupBox(QStringLiteral("名称前缀联想（Trie）"));
    auto* autoLayout = new QVBoxLayout(autoBox);
    autocompleteInput_ = new QLineEdit();
    autocompleteInput_->setPlaceholderText(QStringLiteral("输入前缀，如「故」"));
    autoLayout->addWidget(autocompleteInput_);
    autocompleteList_ = new QListWidget();
    autocompleteList_->setMaximumHeight(150);
    autoLayout->addWidget(autocompleteList_);
    form->addRow(autoBox);

    layout->addWidget(left);

    auto* right = new QGroupBox(QStringLiteral("查询结果"));
    auto* rightLayout = new QVBoxLayout(right);
    queryTable_ = new QTableWidget(0, 6);
    setReadOnlyTable(queryTable_,
                     {QStringLiteral("#"), QStringLiteral("名称"), QStringLiteral("类别"),
                      QStringLiteral("地区"), QStringLiteral("评分"), QStringLiteral("标签")});
    rightLayout->addWidget(queryTable_);
    layout->addWidget(right, 1);

    connect(queryBtn, &QPushButton::clicked, this, &MemberBMainWindow::onQuery);
    connect(autocompleteInput_, &QLineEdit::textEdited, this,
            &MemberBMainWindow::onAutoComplete);
    connect(queryTable_, &QTableWidget::cellClicked, this,
            &MemberBMainWindow::onQueryRowClicked);

    return page;
}

void MemberBMainWindow::onQuery() {
    if (!catalogReady_) {
        setQueryStatus(QStringLiteral("景点目录未载入，无法查询"));
        return;
    }

    ts::ArrayList<std::string> keywords;
    QString raw = queryKeywordInput_->text();
    raw.replace(QStringLiteral("，"), QStringLiteral(" "));
    for (const QString& part : raw.split(QChar::fromLatin1(' '), Qt::SkipEmptyParts)) {
        keywords.pushBack(toStd(part));
    }

    ts::QueryFilter filter;
    filter.category = toStd(queryCategoryCombo_->currentText());
    filter.region = toStd(queryRegionInput_->text());
    filter.tag = toStd(queryTagInput_->text());
    filter.minRating = queryMinRatingSpin_->value();
    filter.maxTicket = queryMaxTicketSpin_->value();
    filter.requireHours = queryRequireHoursCheck_->isChecked();

    const ts::QueryMode mode =
        static_cast<ts::QueryMode>(queryModeCombo_->currentData().toInt());
    ts::QueryStats stats;
    const ts::ArrayList<const ts::PoiCandidate*> hits =
        queryEngine_.query(keywords, &filter, queryLimitSpin_->value(), mode, &stats);

    queryTable_->setRowCount(0);
    queryUids_.clear();
    for (int i = 0; i < hits.size(); ++i) {
        const ts::PoiCandidate& poi = *hits[i];
        const int row = queryTable_->rowCount();
        queryTable_->insertRow(row);
        put(queryTable_, row, 0, QString::number(i + 1));
        put(queryTable_, row, 1, toQt(poi.name));
        put(queryTable_, row, 2, toQt(poi.category));
        put(queryTable_, row, 3, toQt(poi.region));
        put(queryTable_, row, 4, QString::number(poi.rating, 'f', 2));
        put(queryTable_, row, 5, toQt(poi.tags));
        queryUids_.append(poi.uid);
    }

    setQueryStatus(QStringLiteral("%1\n候选 %2 条 -> 返回 %3 条，扫描全表次数 %4，耗时 %5 μs\n"
                                  "索引规模：Trie %6 节点 / 倒排 %7 词条 / %8 倒排项")
                       .arg(QString::fromUtf8(ts::queryModeName(mode)))
                       .arg(stats.candidates)
                       .arg(stats.returned)
                       .arg(stats.scanned)
                       .arg(stats.micros, 0, 'f', 1)
                       .arg(queryEngine_.trieNodeCount())
                       .arg(queryEngine_.tokenCount())
                       .arg(queryEngine_.postingCount()));
}

void MemberBMainWindow::onAutoComplete() {
    if (!catalogReady_) return;
    const QString prefix = autocompleteInput_->text().trimmed();
    autocompleteList_->clear();
    if (prefix.isEmpty()) return;
    const ts::ArrayList<const ts::PoiCandidate*> hints =
        queryEngine_.autoComplete(prefix.toStdString(), 10);
    for (int i = 0; i < hints.size(); ++i) {
        autocompleteList_->addItem(toQt(hints[i]->name));
    }
}

void MemberBMainWindow::onQueryRowClicked(int row, int col) {
    Q_UNUSED(col);
    if (row < 0 || row >= queryUids_.size()) return;
    if (currentUserId_ <= 0) return;
    users_.recordVisit(currentUserId_, queryUids_[row]);
    refreshUserTable();
}

void MemberBMainWindow::setQueryStatus(const QString& text) {
    if (queryStatsLabel_ != nullptr) queryStatsLabel_->setText(text);
}

// ---------------------------------------------------------------------------
// Tab 3：周边设施查询（真实路网距离）
// ---------------------------------------------------------------------------
QWidget* MemberBMainWindow::createNearbyTab() {
    auto* page = new QWidget();
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    auto* left = new QGroupBox(QStringLiteral("查询条件"));
    left->setFixedWidth(340);
    auto* form = new QFormLayout(left);
    form->setSpacing(8);

    siteCombo_ = new QComboBox();
    for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
        const ts::SiteInfo info = ts::Dataset::siteInfo(i);
        siteCombo_->addItem(QStringLiteral("%1 · %2").arg(toQt(info.name), toQt(info.region)), i);
    }
    form->addRow(QStringLiteral("站点"), siteCombo_);

    nearbyPoiCombo_ = new QComboBox();
    form->addRow(QStringLiteral("起点（POI）"), nearbyPoiCombo_);

    nearbyRadiusSpin_ = new QDoubleSpinBox();
    nearbyRadiusSpin_->setRange(1.0, 5000.0);
    nearbyRadiusSpin_->setDecimals(0);
    nearbyRadiusSpin_->setSingleStep(100.0);
    nearbyRadiusSpin_->setValue(600.0);
    form->addRow(QStringLiteral("半径（米）"), nearbyRadiusSpin_);

    nearbyCategoryCombo_ = new QComboBox();
    nearbyCategoryCombo_->setEditable(true);
    nearbyCategoryCombo_->addItem(QStringLiteral(""));
    {
        const char* cats[] = {"商店", "饭店", "洗手间", "图书馆", "食堂",
                              "超市", "咖啡馆", "医务室", "快递站", "停车场"};
        for (const char* c : cats) nearbyCategoryCombo_->addItem(QString::fromUtf8(c));
    }
    form->addRow(QStringLiteral("设施类别"), nearbyCategoryCombo_);

    nearbyModeCombo_ = new QComboBox();
    nearbyModeCombo_->addItem(QStringLiteral("步行"), static_cast<int>(ts::kModeWalk));
    nearbyModeCombo_->addItem(QStringLiteral("步行 + 自行车"),
                              static_cast<int>(ts::kModeWalk | ts::kModeBike));
    nearbyModeCombo_->addItem(QStringLiteral("步行 + 电瓶车"),
                              static_cast<int>(ts::kModeWalk | ts::kModeShuttle));
    form->addRow(QStringLiteral("通行方式"), nearbyModeCombo_);

    nearbyClockSpin_ = new QDoubleSpinBox();
    nearbyClockSpin_->setRange(0.0, 23.99);
    nearbyClockSpin_->setDecimals(2);
    nearbyClockSpin_->setSingleStep(0.5);
    nearbyClockSpin_->setValue(10.0);
    form->addRow(QStringLiteral("时刻（小时）"), nearbyClockSpin_);

    nearbyLimitSpin_ = new QSpinBox();
    nearbyLimitSpin_->setRange(0, 100);
    nearbyLimitSpin_->setValue(10);
    nearbyLimitSpin_->setSpecialValueText(QStringLiteral("不限制"));
    form->addRow(QStringLiteral("返回前 K"), nearbyLimitSpin_);

    auto* queryBtn = new QPushButton(QStringLiteral("查询周边设施"));
    form->addRow(queryBtn);

    nearbyStatsLabel_ = new QLabel(QStringLiteral("等待查询"));
    nearbyStatsLabel_->setWordWrap(true);
    nearbyStatsLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:11px;"));
    form->addRow(nearbyStatsLabel_);

    auto* hint = new QLabel(QStringLiteral(
        "排序依据：Early-Exit Dijkstra 得到的真实路网距离，"
        "直线距离仅作参考列展示，不参与排序。"));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:11px;"));
    form->addRow(hint);

    layout->addWidget(left);

    auto* right = new QGroupBox(QStringLiteral("周边设施（按真实路网距离升序）"));
    auto* rightLayout = new QVBoxLayout(right);
    nearbyTable_ = new QTableWidget(0, 6);
    setReadOnlyTable(nearbyTable_,
                     {QStringLiteral("排名"), QStringLiteral("名称"), QStringLiteral("类别"),
                      QStringLiteral("路网距离(m)"), QStringLiteral("直线(m)"),
                      QStringLiteral("评分")});
    rightLayout->addWidget(nearbyTable_);
    layout->addWidget(right, 1);

    connect(siteCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MemberBMainWindow::onSiteChanged);
    connect(queryBtn, &QPushButton::clicked, this, &MemberBMainWindow::onNearbyQuery);

    return page;
}

void MemberBMainWindow::refreshNearbyPoiList() {
    if (nearbyPoiCombo_ == nullptr) return;
    nearbyPoiCombo_->clear();
    const ts::ArrayList<ts::PoiInfo>& pois = route_.pois();
    for (int i = 0; i < pois.size(); ++i) {
        nearbyPoiCombo_->addItem(QStringLiteral("%1 · %2").arg(toQt(pois[i].name),
                                                              toQt(pois[i].category)));
    }
}

void MemberBMainWindow::onSiteChanged(int index) {
    Q_UNUSED(index);
    route_.selectSite(siteCombo_->currentData().toInt());
    refreshNearbyPoiList();
    setNearbyStatus(QStringLiteral("已切换到 %1（%2 节点 / %3 条道路）")
                        .arg(toQt(route_.site().name))
                        .arg(route_.graph().nodeCount())
                        .arg(route_.graph().edgeCount()));
}

void MemberBMainWindow::onNearbyQuery() {
    if (static_cast<int>(nearbyTable_->rowCount()) >= 0) nearbyTable_->setRowCount(0);
    nearbyNodeIds_.clear();

    const ts::ArrayList<ts::PoiInfo>& pois = route_.pois();
    const int poiIndex = nearbyPoiCombo_->currentIndex();
    if (poiIndex < 0 || poiIndex >= pois.size()) {
        setNearbyStatus(QStringLiteral("没有可用的起点 POI"));
        return;
    }

    ts::NearbyQuery query;
    query.source = pois[poiIndex].nodeId;
    query.radiusMeters = nearbyRadiusSpin_->value();
    query.category = toStd(nearbyCategoryCombo_->currentText());
    query.modeMask = static_cast<uint8_t>(nearbyModeCombo_->currentData().toInt());
    query.clockSeconds = nearbyClockSpin_->value() * 3600.0;
    query.limit = nearbyLimitSpin_->value();

    ts::NearbyStats stats;
    const ts::ArrayList<ts::NearbyItem> items =
        nearby_.query(route_.graph(), pois, query, route_.profile(), &stats);

    for (int i = 0; i < items.size(); ++i) {
        const ts::NearbyItem& item = items[i];
        const int row = nearbyTable_->rowCount();
        nearbyTable_->insertRow(row);
        put(nearbyTable_, row, 0, QString::number(item.rank));
        put(nearbyTable_, row, 1, toQt(item.name));
        put(nearbyTable_, row, 2, toQt(item.category));
        put(nearbyTable_, row, 3, QString::number(item.roadDistance, 'f', 1));
        put(nearbyTable_, row, 4, QString::number(item.straightDistance, 'f', 1));
        put(nearbyTable_, row, 5, QString::number(item.rating, 'f', 2));
        nearbyNodeIds_.append(item.nodeId);
    }

    setNearbyStatus(QStringLiteral("半径内可达 %1 个节点，类别命中 %2 个，Dijkstra 出堆 %3 次，"
                                   "耗时 %4 μs，返回 %5 条")
                        .arg(stats.considered)
                        .arg(stats.matched)
                        .arg(stats.settled)
                        .arg(stats.micros, 0, 'f', 1)
                        .arg(items.size()));
}

void MemberBMainWindow::setNearbyStatus(const QString& text) {
    if (nearbyStatsLabel_ != nullptr) nearbyStatsLabel_->setText(text);
}

// ---------------------------------------------------------------------------
// Tab 4：多用户与兴趣画像
// ---------------------------------------------------------------------------
QWidget* MemberBMainWindow::createUserTab() {
    auto* page = new QWidget();
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    auto* left = new QGroupBox(QStringLiteral("账号列表（点击一行切换当前用户）"));
    auto* leftLayout = new QVBoxLayout(left);
    userTable_ = new QTableWidget(0, 4);
    setReadOnlyTable(userTable_,
                     {QStringLiteral("uid"), QStringLiteral("用户名"),
                      QStringLiteral("兴趣标签"), QStringLiteral("收藏/历史")});
    leftLayout->addWidget(userTable_);

    auto* saveBtn = new QPushButton(QStringLiteral("保存到 data/users/users.csv"));
    leftLayout->addWidget(saveBtn);

    userStatusLabel_ = new QLabel(QStringLiteral("未登录"));
    userStatusLabel_->setWordWrap(true);
    userStatusLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:11px;"));
    leftLayout->addWidget(userStatusLabel_);

    layout->addWidget(left, 2);

    auto* right = new QGroupBox(QStringLiteral("注册 / 登录 / 画像"));
    auto* rightLayout = new QVBoxLayout(right);

    auto* registerBox = new QGroupBox(QStringLiteral("注册新用户"));
    auto* registerForm = new QFormLayout(registerBox);
    registerNameInput_ = new QLineEdit();
    registerPasswordInput_ = new QLineEdit();
    registerPasswordInput_->setEchoMode(QLineEdit::Password);
    registerForm->addRow(QStringLiteral("用户名"), registerNameInput_);
    registerForm->addRow(QStringLiteral("密码（≥4 位）"), registerPasswordInput_);
    auto* registerBtn = new QPushButton(QStringLiteral("注册并登录"));
    registerForm->addRow(registerBtn);
    rightLayout->addWidget(registerBox);

    auto* loginBox = new QGroupBox(QStringLiteral("登录（演示账号口令 demo1234）"));
    auto* loginForm = new QFormLayout(loginBox);
    loginNameInput_ = new QLineEdit();
    loginPasswordInput_ = new QLineEdit();
    loginPasswordInput_->setEchoMode(QLineEdit::Password);
    loginForm->addRow(QStringLiteral("用户名"), loginNameInput_);
    loginForm->addRow(QStringLiteral("密码"), loginPasswordInput_);
    auto* loginRow = new QHBoxLayout();
    auto* loginBtn = new QPushButton(QStringLiteral("登录"));
    auto* logoutBtn = new QPushButton(QStringLiteral("退出登录"));
    loginRow->addWidget(loginBtn);
    loginRow->addWidget(logoutBtn);
    loginForm->addRow(loginRow);
    rightLayout->addWidget(loginBox);

    auto* profileBox = new QGroupBox(QStringLiteral("兴趣画像 / 收藏 / 浏览历史"));
    auto* profileLayout = new QVBoxLayout(profileBox);

    auto* tagRow = new QHBoxLayout();
    interestTagInput_ = new QLineEdit();
    interestTagInput_->setPlaceholderText(QStringLiteral("新兴趣标签，如「古镇」"));
    auto* addTagBtn = new QPushButton(QStringLiteral("添加"));
    auto* saveTagsBtn = new QPushButton(QStringLiteral("保存画像"));
    tagRow->addWidget(interestTagInput_);
    tagRow->addWidget(addTagBtn);
    tagRow->addWidget(saveTagsBtn);
    profileLayout->addLayout(tagRow);

    auto* lists = new QHBoxLayout();
    auto* interestCol = new QVBoxLayout();
    interestCol->addWidget(new QLabel(QStringLiteral("兴趣标签")));
    interestList_ = new QListWidget();
    interestCol->addWidget(interestList_);
    lists->addLayout(interestCol);

    auto* favCol = new QVBoxLayout();
    favCol->addWidget(new QLabel(QStringLiteral("收藏")));
    favoriteList_ = new QListWidget();
    favCol->addWidget(favoriteList_);
    lists->addLayout(favCol);

    auto* histCol = new QVBoxLayout();
    histCol->addWidget(new QLabel(QStringLiteral("浏览历史（最近在前）")));
    historyList_ = new QListWidget();
    histCol->addWidget(historyList_);
    lists->addLayout(histCol);

    profileLayout->addLayout(lists);
    rightLayout->addWidget(profileBox, 1);

    layout->addWidget(right, 3);

    connect(registerBtn, &QPushButton::clicked, this, &MemberBMainWindow::onRegister);
    connect(loginBtn, &QPushButton::clicked, this, &MemberBMainWindow::onLogin);
    connect(logoutBtn, &QPushButton::clicked, this, &MemberBMainWindow::onLogout);
    connect(addTagBtn, &QPushButton::clicked, this, [this]() {
        if (currentUserId_ <= 0) return;
        const QString tag = interestTagInput_->text().trimmed();
        if (tag.isEmpty()) return;
        users_.addInterest(currentUserId_, tag.toStdString());
        interestTagInput_->clear();
        refreshUserTable();
    });
    connect(saveTagsBtn, &QPushButton::clicked, this, &MemberBMainWindow::onSaveInterests);
    connect(saveBtn, &QPushButton::clicked, this, &MemberBMainWindow::onSaveUsersToDisk);
    connect(userTable_, &QTableWidget::cellClicked, this, &MemberBMainWindow::onUserRowClicked);

    return page;
}

void MemberBMainWindow::refreshUserTable() {
    if (userTable_ == nullptr) return;
    userTable_->setRowCount(0);
    for (int i = 0; i < users_.userCount(); ++i) {
        const ts::UserRecord& user = users_.users()[i];
        const int row = userTable_->rowCount();
        userTable_->insertRow(row);
        put(userTable_, row, 0, QString::number(user.uid));
        put(userTable_, row, 1, toQt(user.name));
        QString tags;
        for (int t = 0; t < user.interestTags.size(); ++t) {
            if (t > 0) tags += QStringLiteral("、");
            tags += toQt(user.interestTags[t]);
        }
        put(userTable_, row, 2, tags);
        put(userTable_, row, 3, QStringLiteral("%1 / %2")
                                  .arg(user.favorites.size())
                                  .arg(user.history.size()));
    }
    refreshUserBadge();

    // 当前用户的画像三栏
    if (interestList_ == nullptr) return;
    interestList_->clear();
    favoriteList_->clear();
    historyList_->clear();
    const ts::UserRecord* me = currentUserId_ > 0 ? users_.findByUid(currentUserId_) : nullptr;
    if (me == nullptr) return;
    for (int i = 0; i < me->interestTags.size(); ++i) {
        interestList_->addItem(toQt(me->interestTags[i]));
    }
    for (int i = 0; i < me->favorites.size(); ++i) {
        const ts::PoiCandidate* poi = catalog_.byUid(me->favorites[i]);
        favoriteList_->addItem(poi != nullptr
                                   ? toQt(poi->name)
                                   : QStringLiteral("uid=%1").arg(me->favorites[i]));
    }
    for (int i = 0; i < me->history.size(); ++i) {
        const ts::PoiCandidate* poi = catalog_.byUid(me->history[i]);
        historyList_->addItem(poi != nullptr
                                  ? toQt(poi->name)
                                  : QStringLiteral("uid=%1").arg(me->history[i]));
    }
}

void MemberBMainWindow::refreshUserBadge() {
    if (userBadge_ == nullptr) return;
    if (currentUserId_ > 0) {
        const ts::UserRecord* me = users_.findByUid(currentUserId_);
        userBadge_->setText(QStringLiteral("当前用户：%1 (uid=%2)")
                                .arg(me != nullptr ? toQt(me->name) : QStringLiteral("?"))
                                .arg(currentUserId_));
        userBadge_->setStyleSheet(QStringLiteral(
            "background:#dcfce7; color:#166534; padding:4px 10px; border-radius:10px; font-weight:600;"));
    } else {
        userBadge_->setText(QStringLiteral("当前用户：未登录"));
        userBadge_->setStyleSheet(QStringLiteral(
            "background:#fee2e2; color:#991b1b; padding:4px 10px; border-radius:10px; font-weight:600;"));
    }
}

void MemberBMainWindow::onRegister() {
    const QString name = registerNameInput_->text().trimmed();
    const QString password = registerPasswordInput_->text();
    int uid = -1;
    const ts::UserResult result =
        users_.registerUser(name.toStdString(), password.toStdString(), &uid);
    if (result != ts::UserResult::Ok) {
        userStatusLabel_->setText(QStringLiteral("注册失败：%1")
                                      .arg(QString::fromUtf8(ts::userResultMessage(result))));
        return;
    }
    currentUserId_ = uid;
    userStatusLabel_->setText(QStringLiteral("注册成功，uid=%1，已自动登录").arg(uid));
    refreshUserTable();
}

void MemberBMainWindow::onLogin() {
    int uid = -1;
    const ts::UserResult result = users_.login(loginNameInput_->text().trimmed().toStdString(),
                                               loginPasswordInput_->text().toStdString(), &uid);
    if (result != ts::UserResult::Ok) {
        userStatusLabel_->setText(QStringLiteral("登录失败：%1")
                                      .arg(QString::fromUtf8(ts::userResultMessage(result))));
        return;
    }
    currentUserId_ = uid;
    userStatusLabel_->setText(QStringLiteral("登录成功，uid=%1").arg(uid));
    const ts::UserRecord* me = users_.findByUid(uid);
    if (me != nullptr) {
        QString tags;
        for (int i = 0; i < me->interestTags.size(); ++i) {
            if (i > 0) tags += QStringLiteral(",");
            tags += toQt(me->interestTags[i]);
        }
        if (recommendInterestInput_ != nullptr) recommendInterestInput_->setText(tags);
    }
    refreshUserTable();
}

void MemberBMainWindow::onLogout() {
    currentUserId_ = -1;
    userStatusLabel_->setText(QStringLiteral("已退出登录"));
    refreshUserTable();
}

void MemberBMainWindow::onUserRowClicked(int row, int col) {
    Q_UNUSED(col);
    if (row < 0 || row >= users_.userCount()) return;
    currentUserId_ = users_.users()[row].uid;
    userStatusLabel_->setText(QStringLiteral("已切换到 uid=%1（未校验口令）").arg(currentUserId_));
    const ts::UserRecord* me = users_.findByUid(currentUserId_);
    if (me != nullptr && recommendInterestInput_ != nullptr) {
        QString tags;
        for (int i = 0; i < me->interestTags.size(); ++i) {
            if (i > 0) tags += QStringLiteral(",");
            tags += toQt(me->interestTags[i]);
        }
        recommendInterestInput_->setText(tags);
    }
    refreshUserTable();
}

void MemberBMainWindow::onSaveInterests() {
    if (currentUserId_ <= 0) {
        userStatusLabel_->setText(QStringLiteral("请先登录或选择一个用户"));
        return;
    }
    ts::ArrayList<std::string> tags;
    QString raw = recommendInterestInput_->text();
    raw.replace(QStringLiteral("，"), QStringLiteral(","));
    raw.replace(QStringLiteral(" "), QStringLiteral(","));
    for (const QString& part : raw.split(QChar::fromLatin1(','), Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) tags.pushBack(trimmed.toStdString());
    }
    users_.setInterests(currentUserId_, tags);
    userStatusLabel_->setText(QStringLiteral("兴趣画像已更新（%1 个标签），可回到推荐页重新生成")
                                  .arg(tags.size()));
    refreshUserTable();
}

void MemberBMainWindow::onSaveUsersToDisk() {
    if (usersPath_.isEmpty()) {
        userStatusLabel_->setText(QStringLiteral("未找到 data/users/users.csv，无法保存"));
        return;
    }
    std::string error;
    if (!ts::saveUsers(users_, usersPath_.toStdString(), &error)) {
        userStatusLabel_->setText(QStringLiteral("保存失败：%1").arg(toQt(error)));
        return;
    }
    userStatusLabel_->setText(QStringLiteral("已写入 %1 个用户到 %2")
                                  .arg(users_.userCount())
                                  .arg(usersPath_));
}

// ---------------------------------------------------------------------------
// 自检/演示：驱动四个 Tab 并逐页截图（报告配图 + 自动化验收用）
// ---------------------------------------------------------------------------
void MemberBMainWindow::runDemo(const QString& outDir) {
    QDir().mkpath(outDir);

    // ① 推荐：生成 Top-10，再对第 1 名做一次热度 +100 的动态更新
    tabs_->setCurrentIndex(0);
    onRecommend();
    QApplication::processEvents();
    grab().save(outDir + QStringLiteral("/tab1_recommend.png"));

    if (recommendTable_->rowCount() > 0) {
        recommendTable_->selectRow(0);
        onBumpHeat();
        QApplication::processEvents();
        grab().save(outDir + QStringLiteral("/tab1_dynamic.png"));
    }

    // ② 查询：关键字「山」+ 索引模式
    tabs_->setCurrentIndex(1);
    onQuery();
    autocompleteInput_->setText(QStringLiteral("故"));
    onAutoComplete();
    QApplication::processEvents();
    grab().save(outDir + QStringLiteral("/tab2_query.png"));

    // ③ 周边：选一个校园站点（设施语义完整），起点 POI 0、半径 600 米
    tabs_->setCurrentIndex(2);
    if (siteCombo_->count() > 100) siteCombo_->setCurrentIndex(100);
    if (nearbyPoiCombo_->count() > 0) nearbyPoiCombo_->setCurrentIndex(0);
    onNearbyQuery();
    QApplication::processEvents();
    grab().save(outDir + QStringLiteral("/tab3_nearby.png"));

    // ④ 多用户：登录演示账号
    tabs_->setCurrentIndex(3);
    loginNameInput_->setText(QStringLiteral("xiaoyu"));
    loginPasswordInput_->setText(QStringLiteral("demo1234"));
    onLogin();
    QApplication::processEvents();
    grab().save(outDir + QStringLiteral("/tab4_users.png"));

    // 回到首页（推荐页，带登录用户画像）再截一张总览
    tabs_->setCurrentIndex(0);
    onRecommend();
    QApplication::processEvents();
    grab().save(outDir + QStringLiteral("/tab0_overview.png"));

    qInfo("memberb demo screenshots saved to %s", qPrintable(outDir));
    QCoreApplication::quit();
}

}  // namespace travel::ui
