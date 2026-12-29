// src/ui/member_b_main_window.cpp
// 成员 B：推荐 / 查询 / 周边 / 多用户 四个 Tab 的界面实现
//
// 设计原则：界面只负责「取参数 -> 调后端 -> 展示结果」，不在这里写任何
// 排序、检索、最短路逻辑，课程考核的算法全部位于 src/core 与 src/services。
#include "member_b_main_window.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QDesktopServices>
#include <QEventLoop>
#include <QTimer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <string>

#include "app_icons.h"
#include "app_theme.h"
#include "auth_page.h"
#include "local_backend.h"
#include "map_tiles.h"
#include "motion.h"
#include "nearby_map_widget.h"
#include "spot_preview_card.h"
#include "user_session.h"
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
    table->setShowGrid(false);
    table->setFrameShape(QFrame::NoFrame);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(40);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->horizontalHeader()->setHighlightSections(false);
}

void put(QTableWidget* table, int row, int col, const QString& text) {
    table->setItem(row, col, new QTableWidgetItem(text));
}

QLabel* makeSectionCaption(const QString& text, QWidget* parent) {
    auto* lbl = new QLabel(text, parent);
    lbl->setStyleSheet(QStringLiteral(
        "color:%1; font-size:11.5px; font-weight:700; letter-spacing:0.3px; "
        "background:transparent; border:none; padding-top:2px;")
                           .arg(QString::fromUtf8(ink::kMuted)));
    return lbl;
}

QString filterPillStyle() {
    return QStringLiteral(
        "QPushButton { background:%1; color:%2; border:1px solid %3; border-radius:10px; "
        "padding:5px 8px; font-size:11.5px; font-weight:600; }"
        "QPushButton:hover { background:#E6EEFE; color:%4; border-color:#93C5FD; }"
        "QPushButton:checked { background:%5; color:#FFFFFF; border-color:%5; font-weight:700; }")
        .arg(QString::fromUtf8(bg::kSunken), QString::fromUtf8(ink::kBody),
             QString::fromUtf8(line::kHair), QString::fromUtf8(brand::kDeep),
             QString::fromUtf8(brand::kMain));
}

QString segmentedSortPillStyle() {
    return QStringLiteral(
        "QPushButton { background:transparent; color:%1; border:none; border-radius:9px; "
        "padding:5px 12px; font-size:12px; font-weight:600; }"
        "QPushButton:hover { color:%2; background:rgba(42,91,247,0.08); }"
        "QPushButton:checked { background:%3; color:#FFFFFF; font-weight:700; }")
        .arg(QString::fromUtf8(ink::kMuted), QString::fromUtf8(ink::kTitle),
             QString::fromUtf8(brand::kMain));
}

QString surfaceCardStyle(const QString& objectName, int radius = 16) {
    return QStringLiteral(
        "QFrame#%1 { background:%2; border:1px solid %3; border-radius:%4px; }")
        .arg(objectName, QString::fromUtf8(bg::kSurface), QString::fromUtf8(line::kHair))
        .arg(radius);
}

QString heroGlassPillStyle(const QString& colorHex = QStringLiteral("#E0F2FE"),
                           const QString& bgRgba = QStringLiteral("rgba(255,255,255,0.14)")) {
    return QStringLiteral(
        "background:%1; color:%2; padding:3px 10px; border-radius:9px; "
        "font-size:11.5px; font-weight:600; border:1px solid rgba(255,255,255,0.18);")
        .arg(bgRgba, colorHex);
}

double parseTicketPriceForSort(const std::string& rawTicket) {
    const QString t = QString::fromStdString(rawTicket).trimmed();
    if (t.isEmpty()) return 1e9;
    if (t.contains(QStringLiteral("免费")) || t.contains(QStringLiteral("免票"))) return 0.0;
    static const QRegularExpression re(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    const QRegularExpressionMatch m = re.match(t);
    if (m.hasMatch()) return m.captured(1).toDouble();
    return 1e9;
}

}  // namespace

MemberBMainWindow::MemberBMainWindow(QWidget* parent) : QMainWindow(parent) {
    loadBackendData();

    // 身份中枢：把「谁登录了」从本页私有成员提升为可被外壳 / 个人中心共享的对象。
    // 启动保持未登录（游客），不再默认顶替成第一个账号 —— 那会让「未登录」状态形同虚设。
    session_ = new UserSession(&users_, usersPath_, this);
    session_->setRemoteBacked(remoteReady_);
    // 登录 / 注册的服务器分支收口在 UserSession 里，独立登录页与账号页共用同一份实现
    session_->setRemoteStore(&remote_);
    connect(session_, &UserSession::currentUserChanged, this, &MemberBMainWindow::applySessionUser);
    connect(session_, &UserSession::usersChanged, this, [this]() { refreshUserTable(); });
    connect(session_, &UserSession::profileChanged, this, [this](int) {
        refreshUserTable();
        // 仅同步当前选中景点的收藏按钮态，绝不因为记录浏览足迹/收藏而重算并重置推荐榜单选中行！
        if (spotFavBtn_ != nullptr && currentSpotUid_ >= 0) {
            const bool fav = (currentUserId_ > 0) && users_.isFavorite(currentUserId_, currentSpotUid_);
            spotFavBtn_->setText(fav ? QStringLiteral("♥ 已收藏") : QStringLiteral("♡ 收藏景点"));
        }
        if (queryFavBtn_ != nullptr && currentQuerySpotUid_ >= 0) {
            const bool fav = (currentUserId_ > 0) && users_.isFavorite(currentUserId_, currentQuerySpotUid_);
            queryFavBtn_->setText(fav ? QStringLiteral("♥ 已收藏") : QStringLiteral("♡ 收藏"));
        }
    });
    connect(session_, &UserSession::interestsChanged, this, [this](int uid) {
        if (uid > 0 && uid == currentUserId_ && recommendInterestInput_ != nullptr) {
            if (const ts::UserRecord* me = users_.findByUid(uid)) {
                QString tags;
                for (int i = 0; i < me->interestTags.size(); ++i) {
                    if (i > 0) tags += QStringLiteral(",");
                    tags += toQt(me->interestTags[i]);
                }
                recommendInterestInput_->setText(tags);
            }
        }
        if (catalogReady_) onRecommend();
    });
    connect(session_, &UserSession::remoteBackendChanged, this,
            [this](bool connected, const QString& baseUrl) {
                remoteReady_ = connected;
                if (connected) {
                    remoteStatus_ = QStringLiteral("服务器存储 · %1").arg(baseUrl);
                    refreshUsersFromServer();
                    refreshUserTable();
                }
            });

    setupUi();
    // 同一设备上次勾选过「记住账号」：令牌有效就直接恢复身份。
    // 统一外壳随后会检测到已登录，从而跳过启动登录页。
    QString autoLoginError;
    if (!session_->isLoggedIn() && session_->tryAutoLogin(&autoLoginError)) {
        if (userStatusLabel_ != nullptr) {
            userStatusLabel_->setText(QStringLiteral("已自动登录 · 记住账号（本机令牌）"));
        }
    } else if (!autoLoginError.isEmpty() && userStatusLabel_ != nullptr) {
        userStatusLabel_->setText(QStringLiteral("未自动登录：%1").arg(autoLoginError));
    }
    applySessionUser(session_->currentUid());
    refreshNearbyPoiList();
    if (catalogReady_) {
        onQuery();
    }
    onNearbyQuery();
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
            // 同步并入内置 30 所代表性高校主校区，确保推荐与查询同时覆盖「景点 + 学校」
            catalog_.appendCampusSites();
            catalogReady_ = true;
            recommend_.setCandidates(catalog_.candidates());
            queryEngine_.build(catalog_.candidates());
            // 地区分类目录要在建界面之前准备好：省 / 市下拉直接遍历它
            rebuildRegionIndex();
        }
    }

    // 本地 CSV 始终先读，作为服务器不可用时的离线回退数据
    if (!usersPath_.isEmpty()) {
        std::string error;
        ts::loadUsers(&users_, usersPath_.toStdString(), &error);
    }

    // 探测服务器：在线优先；若指向本机 127.0.0.1 且尚未启动，则自动静默拉起本地平台后端，
    // 确保全部注册用户、游记、评论、关注与私信都沉淀在共享平台库中实现真正互通。
    QString probeError;
    remoteReady_ = remote_.probe(&probeError);
    if (!remoteReady_ && remote_.config().isConfigured()) {
        int localPort = LocalBackend::kDefaultPort;
        if (LocalBackend::isLoopbackUrl(remote_.config().baseUrl, &localPort)) {
            QString bootUrl, bootErr;
            if (LocalBackend::ensureRunning(&bootUrl, &bootErr, localPort)) {
                remoteReady_ = remote_.probe(&probeError);
            }
        }
    }
    if (remoteReady_) {
        refreshUsersFromServer();
        remoteStatus_ = QStringLiteral("互通平台在线 · %1").arg(remote_.config().baseUrl);
    } else {
        remoteStatus_ = QStringLiteral("本地文件存储（服务器不可用：%1）").arg(probeError);
    }
}

// ---------------------------------------------------------------------------
// 服务器存储：账号列表、画像、收藏、足迹
// ---------------------------------------------------------------------------
void MemberBMainWindow::refreshUsersFromServer() {
    QVector<travel::net::RemoteUserSummary> summaries;
    QString error;
    if (!remote_.listUsers(&summaries, &error)) {
        remoteReady_ = false;
        remoteStatus_ = QStringLiteral("服务器读取失败，已回退本地文件：%1").arg(error);
        return;
    }

    // 用服务器数据整体重建内存视图。列表接口出于隐私只给计数，不含他人
    // 收藏/足迹明细（服务端对 /api/users/<uid> 做 uid 一致性校验，越权会 403）。
    // 因此：所有人用摘要渲染；只有「已登录本人」才拉一次完整明细。
    const int keepUid = (session_ != nullptr) ? session_->currentUid() : currentUserId_;
    users_.clear();
    remoteCounts_.clear();
    for (const travel::net::RemoteUserSummary& summary : summaries) {
        remoteCounts_.insert(summary.uid, qMakePair(summary.favoriteCount, summary.historyCount));
        ts::ArrayList<std::string> tags;
        for (const QString& tag : summary.interests) tags.pushBack(tag.toStdString());

        const ts::UserRole summaryRole = summary.role == QStringLiteral("admin")
                                             ? ts::UserRole::kAdmin
                                             : ts::UserRole::kUser;
        if (summary.uid == keepUid && remote_.tokenFor(summary.uid).size() > 0) {
            travel::net::RemoteUserInfo info;
            QString detailError;
            if (remote_.fetchUser(summary.uid, &info, &detailError)) {
                ts::ArrayList<std::string> fullTags;
                for (const QString& tag : info.interests) fullTags.pushBack(tag.toStdString());
                ts::ArrayList<int> favorites;
                for (int uid : info.favorites) favorites.pushBack(uid);
                ts::ArrayList<int> history;
                for (int uid : info.history) history.pushBack(uid);
                users_.upsertProfile(info.uid, info.name.toStdString(), fullTags, favorites,
                                     history,
                                     info.role == QStringLiteral("admin") ? ts::UserRole::kAdmin
                                                                         : ts::UserRole::kUser);
                continue;
            }
            remoteStatus_ = QStringLiteral("读取本人画像失败，已用摘要兜底：%1").arg(detailError);
        }
        // 他人：只保留公开摘要（兴趣标签 + 计数），不伪造收藏/历史明细
        users_.upsertProfile(summary.uid, summary.name.toStdString(), tags, ts::ArrayList<int>(),
                             ts::ArrayList<int>(), summaryRole);
    }
    if (keepUid > 0 && users_.findByUid(keepUid) == nullptr) {
        if (session_ != nullptr) {
            session_->setCurrentUser(-1);
        } else {
            currentUserId_ = -1;
        }
    }
}

void MemberBMainWindow::syncProfileToServer(int uid) {
    if (!remoteReady_ || uid <= 0) return;
    const ts::UserRecord* me = users_.findByUid(uid);
    if (me == nullptr) return;
    QStringList tags;
    for (int i = 0; i < me->interestTags.size(); ++i) tags << toQt(me->interestTags[i]);
    QString error;
    if (!remote_.pushInterests(uid, tags, &error)) {
        userStatusLabel_->setText(QStringLiteral("画像已存本地，但同步服务器失败：%1").arg(error));
    }
}

void MemberBMainWindow::syncFavoriteToServer(int uid, int poiUid, bool on) {
    if (!remoteReady_) return;
    QString error;
    if (!remote_.pushFavorite(uid, poiUid, on, &error)) {
        setRecommendStatus(QStringLiteral("收藏已存本地，但同步服务器失败：%1").arg(error));
    }
}

void MemberBMainWindow::syncVisitToServer(int uid, int poiUid) {
    if (!remoteReady_) return;
    QString error;
    if (!remote_.pushVisit(uid, poiUid, &error)) {
        // 足迹同步失败不打扰用户，只在状态栏留痕
        remoteStatus_ = QStringLiteral("足迹同步失败：%1").arg(error);
    }
}

void MemberBMainWindow::reportStorageMode(const QString& action, const QString& serverError) {
    if (userStatusLabel_ == nullptr) return;
    if (serverError.isEmpty()) {
        userStatusLabel_->setText(QStringLiteral("%1（服务器存储：%2）")
                                      .arg(action, remote_.config().baseUrl));
    } else {
        userStatusLabel_->setText(QStringLiteral("%1（已回退本地文件：%2）").arg(action, serverError));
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

    auto* switchLbl = new QLabel(QStringLiteral("快捷账号:"));
    switchLbl->setStyleSheet(QStringLiteral("color:#475569; font-weight:600; margin-left:6px;"));
    topBar->addWidget(switchLbl);

    quickUserCombo_ = new QComboBox();
    quickUserCombo_->setMinimumWidth(140);
    quickUserCombo_->setToolTip(QStringLiteral("查看当前身份或切换到其他账号（切换需输入该账号口令）"));
    connect(quickUserCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MemberBMainWindow::onQuickUserSwitch);
    topBar->addWidget(quickUserCombo_);

    userBadge_ = new QLabel();
    topBar->addWidget(userBadge_);
    root->addLayout(topBar);

    tabs_ = new QTabWidget(central);
    tabs_->addTab(createRecommendTab(), QStringLiteral("① Top-K 推荐"));
    tabs_->addTab(createQueryTab(), QStringLiteral("② 多关键字查询"));
    tabs_->addTab(createNearbyTab(), QStringLiteral("③ 周边设施查询"));
    tabs_->addTab(createUserTab(), QStringLiteral("④ 多用户与兴趣画像"));
    root->addWidget(tabs_, 1);

    setupSpotHoverPreview();
    setCentralWidget(central);
}

// ---------------------------------------------------------------------------
// Tab 1：Top-K 推荐
// ---------------------------------------------------------------------------
QWidget* MemberBMainWindow::createRecommendTab() {
    auto* page = new QWidget();
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(14);

    // 左侧现代化筛选卡片（更宽裕的 362px 垂直流式布局，彻底告别下拉文字裁切）
    auto* leftCard = new QFrame(page);
    leftCard->setObjectName(QStringLiteral("RecFilterCard"));
    leftCard->setFixedWidth(362);
    leftCard->setStyleSheet(surfaceCardStyle(QStringLiteral("RecFilterCard"), 16));
    applyCardShadow(leftCard, 22, 6, 18);

    auto* leftVBox = new QVBoxLayout(leftCard);
    leftVBox->setContentsMargins(18, 16, 18, 16);
    leftVBox->setSpacing(10);

    auto* leftTitle = new QLabel(QStringLiteral("🎯 个性化推荐筛选"), leftCard);
    leftTitle->setStyleSheet(QStringLiteral(
        "color:%1; font-size:15px; font-weight:800; background:transparent; border:none;")
                                 .arg(QString::fromUtf8(ink::kTitle)));
    leftVBox->addWidget(leftTitle);

    leftVBox->addWidget(makeSectionCaption(QStringLiteral("兴趣标签（逗号或空格分隔，输入地名自动转地区）"), leftCard));
    recommendInterestInput_ = new QLineEdit(QStringLiteral("山,湖泊"), leftCard);
    recommendInterestInput_->setClearButtonEnabled(true);
    recommendInterestInput_->setMinimumHeight(36);
    recommendInterestInput_->setPlaceholderText(QStringLiteral("如：山,湖泊、古镇、博物馆，留空按综合热度"));
    recommendInterestInput_->setToolTip(
        QStringLiteral("兴趣标签，用逗号或空格分隔；留空则只看评分与热度"));
    leftVBox->addWidget(recommendInterestInput_);

    // 快捷场景胶囊（可勾选高亮态）
    leftVBox->addWidget(makeSectionCaption(QStringLiteral("快捷兴趣场景"), leftCard));
    auto* pillGrid = new QGridLayout();
    pillGrid->setSpacing(6);
    recommendSceneBtns_.clear();
    const QString pillQss = filterPillStyle();
    struct SceneSpec { const char* label; const char* tags; };
    const SceneSpec scenes[] = {
        {"🏔️ 山水风光", "名山峡谷,湖泊水景,山,湖泊"},
        {"🏯 历史古迹", "历史古迹,古典园林,古镇古街,博物馆"},
        {"🎡 主题亲子", "主题游乐园,动物水族馆,公园植物园"},
        {"🔥 全网热门", ""},
    };
    for (int i = 0; i < 4; ++i) {
        auto* p = new QPushButton(QString::fromUtf8(scenes[i].label), leftCard);
        p->setCheckable(true);
        p->setCursor(Qt::PointingHandCursor);
        p->setMinimumHeight(32);
        p->setStyleSheet(pillQss);
        const QString tags = QString::fromUtf8(scenes[i].tags);
        connect(p, &QPushButton::clicked, this, [this, p, tags]() {
            for (QPushButton* b : recommendSceneBtns_) b->setChecked(b == p);
            recommendInterestInput_->setText(tags);
            onRecommend();
        });
        recommendSceneBtns_.append(p);
        pillGrid->addWidget(p, i / 2, i % 2);
    }
    leftVBox->addLayout(pillGrid);

    // 地区分类：省 → 市 级联（充足宽度，绝不裁切「全部地区」）
    leftVBox->addWidget(makeSectionCaption(QStringLiteral("地区分类（省 / 市级联）"), leftCard));
    recommendProvinceCombo_ = new QComboBox(leftCard);
    recommendProvinceCombo_->setMinimumHeight(34);
    recommendProvinceCombo_->setToolTip(QStringLiteral("按省份收窄候选集；推荐算法只在省内的景点里比 Top-K"));
    recommendCityCombo_ = new QComboBox(leftCard);
    recommendCityCombo_->setMinimumHeight(34);
    recommendCityCombo_->setToolTip(QStringLiteral("进一步按城市收窄；选「全部」即整省"));
    auto* recommendRegionRow = new QHBoxLayout();
    recommendRegionRow->setSpacing(8);
    recommendRegionRow->addWidget(recommendProvinceCombo_, 3);
    recommendRegionRow->addWidget(recommendCityCombo_, 2);
    leftVBox->addLayout(recommendRegionRow);
    fillRegionCombos(recommendProvinceCombo_, recommendCityCombo_);

    // 排序算法 + Top-K 数量
    auto* algoRow = new QHBoxLayout();
    algoRow->setSpacing(8);
    auto* algoCol = new QVBoxLayout();
    algoCol->setSpacing(4);
    algoCol->addWidget(makeSectionCaption(QStringLiteral("排序算法"), leftCard));
    recommendAlgoCombo_ = new QComboBox(leftCard);
    recommendAlgoCombo_->setMinimumHeight(34);
    recommendAlgoCombo_->addItem(QStringLiteral("最小堆 Top-K · O(N log K)"),
                                 static_cast<int>(ts::RecommendAlgo::MinHeapTopK));
    recommendAlgoCombo_->addItem(QStringLiteral("快速排序全排 · O(N log N)"),
                                 static_cast<int>(ts::RecommendAlgo::QuickSortAll));
    recommendAlgoCombo_->addItem(QStringLiteral("归并排序全排 · O(N log N)"),
                                 static_cast<int>(ts::RecommendAlgo::MergeSortAll));
    algoCol->addWidget(recommendAlgoCombo_);

    auto* kCol = new QVBoxLayout();
    kCol->setSpacing(4);
    kCol->addWidget(makeSectionCaption(QStringLiteral("数量 K"), leftCard));
    recommendKSpin_ = new QSpinBox(leftCard);
    recommendKSpin_->setRange(1, 50);
    recommendKSpin_->setValue(10);
    recommendKSpin_->setMinimumHeight(34);
    recommendKSpin_->setFixedWidth(98);
    kCol->addWidget(recommendKSpin_);

    algoRow->addLayout(algoCol, 1);
    algoRow->addLayout(kCol);
    leftVBox->addLayout(algoRow);

    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(8);
    auto* recBtn = new QPushButton(QStringLiteral("✨ 生成推荐"), leftCard);
    recBtn->setMinimumHeight(38);
    recBtn->setCursor(Qt::PointingHandCursor);
    auto* heatBtn = new QPushButton(QStringLiteral("🔥 热度 +100"), leftCard);
    heatBtn->setProperty("role", QStringLiteral("accent"));
    heatBtn->setMinimumHeight(38);
    heatBtn->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(recBtn, 3);
    buttons->addWidget(heatBtn, 2);
    leftVBox->addLayout(buttons);

    auto* favBtn = new QPushButton(QStringLiteral("♡ 收藏 / 取消收藏选中景点"), leftCard);
    favBtn->setProperty("role", QStringLiteral("secondary"));
    favBtn->setMinimumHeight(34);
    favBtn->setCursor(Qt::PointingHandCursor);
    leftVBox->addWidget(favBtn);

    recommendStatsLabel_ = new QLabel(QStringLiteral("等待查询"), leftCard);
    recommendStatsLabel_->setWordWrap(true);
    recommendStatsLabel_->setStyleSheet(QStringLiteral(
        "background:%1; border:1px solid %2; border-radius:11px; padding:10px 12px; "
        "color:%3; font-size:11.5px; line-height:1.45;")
                                            .arg(QString::fromUtf8(bg::kSunken),
                                                 QString::fromUtf8(line::kHair),
                                                 QString::fromUtf8(ink::kBody)));
    leftVBox->addWidget(recommendStatsLabel_);
    leftVBox->addStretch(1);

    layout->addWidget(leftCard);

    auto* rightPanel = new QWidget();
    auto* rightVBox = new QVBoxLayout(rightPanel);
    rightVBox->setContentsMargins(0, 0, 0, 0);
    rightVBox->setSpacing(12);

    // 顶部深海极光自绘「焦点景点详情卡」
    auto* spotCard = new GradientPanel(GradientPanel::Surface::Hero, rightPanel);
    spotCard->setObjectName(QStringLiteral("SpotDetailCard"));
    applyCardShadow(spotCard, 26, 8, 26);
    auto* spotLayout = new QHBoxLayout(spotCard);
    spotLayout->setContentsMargins(22, 16, 22, 16);
    spotLayout->setSpacing(14);

    auto* spotInfoCol = new QVBoxLayout();
    spotInfoCol->setSpacing(4);
    spotCardTitle_ = new QLabel(QStringLiteral("精选目的地详情"), spotCard);
    spotCardTitle_->setStyleSheet(QStringLiteral(
        "color:#ffffff; font-size:19px; font-weight:800; border:none; background:transparent;"));
    spotCardMeta_ = new QLabel(QStringLiteral("点击下方排行榜任意景点，查看评分、热度与归属地区"), spotCard);
    spotCardMeta_->setWordWrap(true);
    spotCardMeta_->setStyleSheet(QStringLiteral(
        "color:#dbeafe; font-size:12.5px; border:none; background:transparent;"));
    spotCardSummary_ = new QLabel(QString(), spotCard);
    spotCardSummary_->setWordWrap(true);
    spotCardSummary_->setStyleSheet(QStringLiteral(
        "color:rgba(224,242,254,0.90); font-size:11.5px; border:none; background:transparent;"));
    spotCardSummary_->setVisible(false);
    spotInfoCol->addWidget(spotCardTitle_);
    spotInfoCol->addWidget(spotCardMeta_);
    spotInfoCol->addWidget(spotCardSummary_);
    spotLayout->addLayout(spotInfoCol, 1);

    auto* spotRightCol = new QVBoxLayout();
    spotRightCol->setSpacing(8);
    spotRightCol->setAlignment(Qt::AlignVCenter | Qt::AlignRight);

    auto* spotMetricRow = new QHBoxLayout();
    spotMetricRow->setSpacing(8);
    spotCardRating_ = new QLabel(QStringLiteral("★ --"), spotCard);
    spotCardRating_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.16); color:#fde047; padding:6px 12px; "
        "border-radius:10px; font-size:14.5px; font-weight:800; border:1px solid rgba(255,255,255,0.22);"));
    spotCardHeat_ = new QLabel(QStringLiteral("🔥 --"), spotCard);
    spotCardHeat_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.16); color:#ffffff; padding:6px 12px; "
        "border-radius:10px; font-size:12.5px; font-weight:700; border:1px solid rgba(255,255,255,0.22);"));
    spotMetricRow->addStretch(1);
    spotMetricRow->addWidget(spotCardRating_);
    spotMetricRow->addWidget(spotCardHeat_);
    spotRightCol->addLayout(spotMetricRow);

    auto* spotActRow = new QHBoxLayout();
    spotActRow->setSpacing(8);
    spotDetailBtn_ = new QPushButton(QStringLiteral("📄 查看全部信息"), spotCard);
    spotDetailBtn_->setCursor(Qt::PointingHandCursor);
    spotDetailBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(56,189,248,0.24); color:#ffffff; border:1px solid rgba(186,230,253,0.45); "
        "border-radius:10px; padding:6px 12px; font-size:12px; font-weight:700; }"
        "QPushButton:hover { background:rgba(56,189,248,0.38); }"
        "QPushButton:disabled { opacity:0.5; }"));
    spotFavBtn_ = new QPushButton(QStringLiteral("♡ 收藏景点"), spotCard);
    spotFavBtn_->setCursor(Qt::PointingHandCursor);
    spotFavBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.18); color:#ffffff; border:1px solid rgba(255,255,255,0.36); "
        "border-radius:10px; padding:6px 13px; font-size:12px; font-weight:700; }"
        "QPushButton:hover { background:rgba(255,255,255,0.30); }"));

    spotNavBtn_ = new QPushButton(QStringLiteral("去地图导航 →"), spotCard);
    spotNavBtn_->setCursor(Qt::PointingHandCursor);
    spotNavBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:#ffffff; color:#1d4ed8; border:none; "
        "border-radius:10px; padding:7px 15px; font-size:12px; font-weight:800; }"
        "QPushButton:hover { background:#eff6ff; }"));
    spotActRow->addStretch(1);
    spotActRow->addWidget(spotDetailBtn_);
    spotActRow->addWidget(spotFavBtn_);
    spotActRow->addWidget(spotNavBtn_);
    spotRightCol->addLayout(spotActRow);

    spotLayout->addLayout(spotRightCol);
    rightVBox->addWidget(spotCard);

    // 排行榜卡片容器
    auto* rightCard = new QFrame(rightPanel);
    rightCard->setObjectName(QStringLiteral("RecTableCard"));
    rightCard->setStyleSheet(surfaceCardStyle(QStringLiteral("RecTableCard"), 16));
    applyCardShadow(rightCard, 22, 6, 18);
    auto* rightLayout = new QVBoxLayout(rightCard);
    rightLayout->setContentsMargins(16, 14, 16, 14);
    rightLayout->setSpacing(10);

    auto* tableHead = new QHBoxLayout();
    auto* tableTitle = new QLabel(QStringLiteral("🏆 个性化推荐排行榜"), rightCard);
    tableTitle->setStyleSheet(QStringLiteral(
        "color:%1; font-size:14.5px; font-weight:800; background:transparent; border:none;")
                                  .arg(QString::fromUtf8(ink::kTitle)));
    auto* tableHint = new QLabel(QStringLiteral("单击预览详情 · 双击直达实景地图导航"), rightCard);
    tableHint->setStyleSheet(QStringLiteral(
        "color:%1; font-size:11.5px; background:transparent; border:none;")
                                 .arg(QString::fromUtf8(ink::kMuted)));
    tableHead->addWidget(tableTitle);
    tableHead->addStretch(1);
    tableHead->addWidget(tableHint);
    rightLayout->addLayout(tableHead);

    recommendTable_ = new QTableWidget(0, 7, rightCard);
    setReadOnlyTable(recommendTable_,
                     {QStringLiteral("排名"), QStringLiteral("名称"), QStringLiteral("类别"),
                      QStringLiteral("地区"), QStringLiteral("综合得分"), QStringLiteral("评分"),
                      QStringLiteral("热度")});
    recommendTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    recommendTable_->setColumnWidth(0, 68);
    recommendTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    recommendTable_->setColumnWidth(4, 92);
    recommendTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
    recommendTable_->setColumnWidth(5, 84);
    recommendTable_->horizontalHeader()->setSectionResizeMode(6, QHeaderView::Fixed);
    recommendTable_->setColumnWidth(6, 90);
    rightLayout->addWidget(recommendTable_, 1);
    rightVBox->addWidget(rightCard, 1);
    layout->addWidget(rightPanel, 1);

    auto emitNavigateForUid = [this](int uid, const QString& fallbackName) {
        const ts::PoiCandidate* poi = (uid >= 0) ? catalog_.byUid(uid) : nullptr;
        if (poi != nullptr) {
            const bool isCampus = toQt(poi->category).contains(QStringLiteral("大学")) ||
                                  toQt(poi->name).contains(QStringLiteral("大学"));
            emit navigateToSiteRequested(toQt(poi->name), toQt(poi->region),
                                         poi->latitude, poi->longitude, isCampus);
        } else if (!fallbackName.isEmpty()) {
            emit navigateToSiteRequested(fallbackName, QString(), 0.0, 0.0, false);
        }
    };

    connect(recBtn, &QPushButton::clicked, this, &MemberBMainWindow::onRecommend);
    connect(heatBtn, &QPushButton::clicked, this, &MemberBMainWindow::onBumpHeat);
    connect(favBtn, &QPushButton::clicked, this, &MemberBMainWindow::onToggleFavorite);
    connect(spotDetailBtn_, &QPushButton::clicked, this, [this]() {
        if (currentSpotUid_ >= 0) showSpotFullDetailDialog(currentSpotUid_);
    });
    connect(spotFavBtn_, &QPushButton::clicked, this, &MemberBMainWindow::onToggleFavorite);
    connect(spotNavBtn_, &QPushButton::clicked, this, [this, emitNavigateForUid]() {
        emitNavigateForUid(currentSpotUid_, currentSpotName_);
    });
    connect(recommendInterestInput_, &QLineEdit::returnPressed, this, &MemberBMainWindow::onRecommend);
    connect(recommendKSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { onRecommend(); });
    connect(recommendAlgoCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onRecommend(); });
    connect(recommendTable_, &QTableWidget::cellClicked, this,
            &MemberBMainWindow::onRecommendRowClicked);
    connect(recommendTable_, &QTableWidget::currentCellChanged, this,
            [this](int currentRow, int, int previousRow, int) {
                if (currentRow >= 0 && currentRow != previousRow) {
                    updateSpotlightCard(currentRow);
                }
            });
    connect(recommendTable_, &QTableWidget::cellDoubleClicked, this, [this, emitNavigateForUid](int row, int) {
        updateSpotlightCard(row);
        emitNavigateForUid(currentSpotUid_, currentSpotName_);
    });

    return page;
}

// ---------------------------------------------------------------------------
// 地区分类：省 → 市
// ---------------------------------------------------------------------------
void MemberBMainWindow::rebuildRegionIndex() {
    regionTree_.clear();
    if (!catalogReady_) return;
    const ts::ArrayList<ts::PoiCandidate>& items = catalog_.items();
    for (int i = 0; i < items.size(); ++i) {
        // 目录里的 region 是「省 市」拼接（见 attraction_catalog.cpp）；
        // 少数只有一级（如直辖市），此时省与市同名。
        const QString region = toQt(items[i].region).trimmed();
        if (region.isEmpty()) continue;
        const int space = region.indexOf(QLatin1Char(' '));
        const QString province = space > 0 ? region.left(space) : region;
        const QString city = space > 0 ? region.mid(space + 1).trimmed() : region;
        regionTree_[province][city.isEmpty() ? province : city] += 1;
    }
}

void MemberBMainWindow::fillRegionCombos(QComboBox* province, QComboBox* city) {
    if (province == nullptr || city == nullptr) return;
    province->clear();
    int total = 0;
    for (auto p = regionTree_.constBegin(); p != regionTree_.constEnd(); ++p) {
        int count = 0;
        for (auto c = p.value().constBegin(); c != p.value().constEnd(); ++c) count += c.value();
        total += count;
    }
    province->addItem(QStringLiteral("全部地区"), QString());
    province->setItemData(0, QStringLiteral("全部 %1 个景点").arg(total), Qt::ToolTipRole);
    for (auto p = regionTree_.constBegin(); p != regionTree_.constEnd(); ++p) {
        int count = 0;
        for (auto c = p.value().constBegin(); c != p.value().constEnd(); ++c) count += c.value();
        province->addItem(p.key(), p.key());
        province->setItemData(province->count() - 1, QStringLiteral("%1 · %2 个景点").arg(p.key()).arg(count), Qt::ToolTipRole);
    }
    syncCityCombo(province, city);

    // 只在首次填充时接线，避免重复连接导致一次切换触发多次查询
    if (!province->property("regionWired").toBool()) {
        province->setProperty("regionWired", true);
        connect(province, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, province, city](int) {
                    syncCityCombo(province, city);
                    if (province == recommendProvinceCombo_) {
                        applyRecommendRegionFilter();
                        onRecommend();
                    } else if (province == queryProvinceCombo_) {
                        onQuery();
                    }
                });
        connect(city, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, province](int) {
                    if (province == recommendProvinceCombo_) {
                        applyRecommendRegionFilter();
                        onRecommend();
                    } else if (province == queryProvinceCombo_) {
                        onQuery();
                    }
                });
    }
}

void MemberBMainWindow::syncCityCombo(QComboBox* province, QComboBox* city) {
    if (province == nullptr || city == nullptr) return;
    const QString selected = province->currentData().toString();
    const QSignalBlocker blocker(city);
    city->clear();
    city->addItem(QStringLiteral("全部"), QString());
    city->setItemData(0, QStringLiteral("该省全部城市"), Qt::ToolTipRole);
    if (selected.isEmpty() || !regionTree_.contains(selected)) {
        city->setEnabled(false);
        city->setCurrentIndex(0);
        return;
    }
    city->setEnabled(true);
    const QMap<QString, int>& cities = regionTree_.value(selected);
    for (auto c = cities.constBegin(); c != cities.constEnd(); ++c) {
        city->addItem(c.key(), c.key());
        city->setItemData(city->count() - 1, QStringLiteral("%1 · %2 个景点").arg(c.key()).arg(c.value()), Qt::ToolTipRole);
    }
}

QString MemberBMainWindow::regionFilterOf(QComboBox* province, QComboBox* city) const {
    if (city != nullptr) {
        const QString selectedCity = city->currentData().toString();
        if (!selectedCity.isEmpty()) return selectedCity;
    }
    return province != nullptr ? province->currentData().toString() : QString();
}

bool MemberBMainWindow::locateRegion(const QString& keyword, QString* province,
                                     QString* city) const {
    if (province == nullptr || city == nullptr) return false;
    QString key = keyword.trimmed();
    if (key.isEmpty()) return false;
    // 「上海市」「浙江省」「广西壮族自治区」都按短名处理，和地区目录保持同一口径
    static const QStringList kSuffixes{QStringLiteral("特别行政区"), QStringLiteral("自治区"),
                                       QStringLiteral("自治州"), QStringLiteral("地区"),
                                       QStringLiteral("省"), QStringLiteral("市")};
    for (const QString& suffix : kSuffixes) {
        if (key.size() > suffix.size() && key.endsWith(suffix)) {
            key.chop(suffix.size());
            break;
        }
    }
    if (key.isEmpty()) return false;
    // 单字（如「州」）会把「杭州 / 苏州」一并命中，不足以判定地区
    if (key.size() < 2) return false;
    if (regionTree_.contains(key)) {
        *province = key;
        city->clear();
        return true;
    }
    for (auto p = regionTree_.constBegin(); p != regionTree_.constEnd(); ++p) {
        if (p.value().contains(key)) {
            *province = p.key();
            *city = key;
            return true;
        }
    }
    return false;
}

bool MemberBMainWindow::applyRegionKeyword(QString* consumed) {
    if (consumed != nullptr) consumed->clear();
    if (recommendInterestInput_ == nullptr || recommendProvinceCombo_ == nullptr ||
        !catalogReady_) {
        return false;
    }
    QString raw = recommendInterestInput_->text();
    raw.replace(QStringLiteral("，"), QStringLiteral(","));
    raw.replace(QStringLiteral(" "), QStringLiteral(","));
    const QStringList parts = raw.split(QChar::fromLatin1(','), Qt::SkipEmptyParts);
    if (parts.isEmpty()) return false;

    QString hitProvince;
    QString hitCity;
    QString hitWord;
    QStringList remain;
    for (const QString& part : parts) {
        const QString trimmed = part.trimmed();
        if (trimmed.isEmpty()) continue;
        QString p;
        QString c;
        // 只把第一个地名当地区；其余仍按兴趣标签处理（如「上海,亲子」）
        if (hitWord.isEmpty() && locateRegion(trimmed, &p, &c)) {
            hitProvince = p;
            hitCity = c;
            hitWord = trimmed;
        } else {
            remain << trimmed;
        }
    }
    if (hitWord.isEmpty()) return false;

    const QString target = hitCity.isEmpty() ? hitProvince : hitCity;
    const QString current = regionFilterOf(recommendProvinceCombo_, recommendCityCombo_);
    if (current.isEmpty() || !(current.startsWith(target) || target.startsWith(current))) {
        // 推荐页与查询页共用同一套分类：两处一起切，避免来回切页后状态互相矛盾
        QComboBox* const combos[2] = {recommendProvinceCombo_, queryProvinceCombo_};
        for (QComboBox* provinceCombo : combos) {
            if (provinceCombo == nullptr) continue;
            const int pIdx = provinceCombo->findData(hitProvince);
            if (pIdx < 0) continue;
            QComboBox* cityCombo = (provinceCombo == recommendProvinceCombo_)
                                       ? recommendCityCombo_
                                       : queryCityCombo_;
            {
                const QSignalBlocker blocker(provinceCombo);
                provinceCombo->setCurrentIndex(pIdx);
                syncCityCombo(provinceCombo, cityCombo);
            }
            if (cityCombo != nullptr) {
                const int cIdx = hitCity.isEmpty() ? 0 : cityCombo->findData(hitCity);
                const QSignalBlocker blocker(cityCombo);
                cityCombo->setCurrentIndex(cIdx >= 0 ? cIdx : 0);
            }
        }
        applyRecommendRegionFilter();
    }

    // 把地名从兴趣标签里移除：它是地区条件，不该再参与兴趣加权
    recommendInterestInput_->setText(remain.join(QStringLiteral(", ")));
    if (consumed != nullptr) *consumed = hitWord;
    return true;
}

void MemberBMainWindow::applyRecommendRegionFilter() {
    if (!catalogReady_) return;
    const QString region = regionFilterOf(recommendProvinceCombo_, recommendCityCombo_);
    if (region.isEmpty()) {
        recommend_.setCandidates(catalog_.candidates());
        return;
    }
    // 地区筛选在界面层完成：推荐引擎只会遍历传入的候选集，
    // 因此把「该地区的子集」交给它，算法本身不必知道地区概念（也不破坏三种排序的可比性）。
    const std::string needle = toStd(region);
    ts::ArrayList<ts::PoiCandidate> filtered;
    const ts::ArrayList<ts::PoiCandidate>& all = catalog_.items();
    for (int i = 0; i < all.size(); ++i) {
        if (all[i].region.find(needle) != std::string::npos) filtered.pushBack(all[i]);
    }
    recommend_.setCandidates(filtered);
}

ts::UserInterest MemberBMainWindow::currentInterest() const {
    ts::UserInterest interest;
    // 始终优先响应输入框中的实时兴趣标签（登录/切换用户时会自动同步用户画像到输入框）
    QString raw = recommendInterestInput_ != nullptr ? recommendInterestInput_->text()
                                                     : QString();
    raw.replace(QStringLiteral("，"), QStringLiteral(","));
    raw.replace(QStringLiteral(" "), QStringLiteral(","));
    for (const QString& part : raw.split(QChar::fromLatin1(','), Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) interest.tags.pushBack(trimmed.toStdString());
    }
    return interest;
}

void MemberBMainWindow::fillRecommendTable(const ts::ArrayList<ts::RecommendItem>& items,
                                           int preferredUid) {
    const QSignalBlocker tableBlocker(recommendTable_);
    recommendTable_->setRowCount(0);
    recommendUids_.clear();
    int selectIdx = 0;
    for (int i = 0; i < items.size(); ++i) {
        const ts::RecommendItem& item = items[i];
        const int row = recommendTable_->rowCount();
        recommendTable_->insertRow(row);

        auto* rankItem = new QTableWidgetItem(QStringLiteral("#%1").arg(item.rank));
        rankItem->setTextAlignment(Qt::AlignCenter);
        QFont rf = rankItem->font();
        rf.setBold(true);
        rankItem->setFont(rf);
        if (item.rank == 1) rankItem->setForeground(QColor(217, 119, 6));
        else if (item.rank == 2) rankItem->setForeground(QColor(71, 85, 105));
        else if (item.rank == 3) rankItem->setForeground(QColor(180, 83, 9));
        else rankItem->setForeground(QColor(100, 116, 139));
        recommendTable_->setItem(row, 0, rankItem);

        auto* nameItem = new QTableWidgetItem(toQt(item.name));
        QFont nf = nameItem->font();
        nf.setBold(true);
        nameItem->setFont(nf);
        recommendTable_->setItem(row, 1, nameItem);

        put(recommendTable_, row, 2, toQt(item.category));
        put(recommendTable_, row, 3, toQt(item.region));

        auto* scoreItem = new QTableWidgetItem(QString::number(item.score, 'f', 4));
        scoreItem->setTextAlignment(Qt::AlignCenter);
        scoreItem->setForeground(QColor(37, 99, 235));
        recommendTable_->setItem(row, 4, scoreItem);

        auto* ratingItem = new QTableWidgetItem(QStringLiteral("★ %1").arg(item.rating, 0, 'f', 2));
        ratingItem->setTextAlignment(Qt::AlignCenter);
        ratingItem->setForeground(QColor(217, 119, 6));
        recommendTable_->setItem(row, 5, ratingItem);

        auto* heatItem = new QTableWidgetItem(QString::number(item.heat, 'f', 0));
        heatItem->setTextAlignment(Qt::AlignCenter);
        recommendTable_->setItem(row, 6, heatItem);

        recommendUids_.append(item.uid);
        if (preferredUid >= 0 && item.uid == preferredUid) {
            selectIdx = row;
        }
    }
    if (recommendTable_->rowCount() > 0) {
        recommendTable_->setCurrentCell(selectIdx, 1);
        recommendTable_->selectRow(selectIdx);
        updateSpotlightCard(selectIdx);
    } else if (spotCardTitle_ != nullptr) {
        currentSpotName_.clear();
        currentSpotUid_ = -1;
        spotCardTitle_->setText(QStringLiteral("暂无符合条件的推荐景点"));
        spotCardMeta_->setText(QStringLiteral("请放宽地区筛选或修改兴趣标签后重试"));
        if (spotCardSummary_ != nullptr) {
            spotCardSummary_->clear();
            spotCardSummary_->setVisible(false);
        }
        if (spotCardRating_ != nullptr) spotCardRating_->setText(QStringLiteral("★ --"));
        if (spotCardHeat_ != nullptr) spotCardHeat_->setText(QStringLiteral("🔥 --"));
        if (spotDetailBtn_ != nullptr) spotDetailBtn_->setEnabled(false);
    }
}

void MemberBMainWindow::updateSpotlightCard(int row) {
    if (!spotCardTitle_ || row < 0 || row >= recommendTable_->rowCount()) return;
    if (!recommendTable_->item(row, 1)) return;
    const QString name = recommendTable_->item(row, 1)->text();
    const QString cat = recommendTable_->item(row, 2)->text();
    const QString region = recommendTable_->item(row, 3)->text();
    const QString score = recommendTable_->item(row, 4)->text();
    const QString rating = recommendTable_->item(row, 5)->text().remove(QStringLiteral("★ ")).trimmed();
    const QString heat = recommendTable_->item(row, 6)->text();

    currentSpotName_ = name;
    currentSpotUid_ = (row < recommendUids_.size()) ? recommendUids_[row] : -1;
    spotCardTitle_->setText(QStringLiteral("#%1  %2").arg(row + 1).arg(name));
    QString geoTxt;
    QString previewLine;
    if (const ts::PoiCandidate* poi = (currentSpotUid_ >= 0) ? catalog_.byUid(currentSpotUid_) : nullptr) {
        if (poi->latitude > 15.0 && poi->longitude > 70.0) {
            geoTxt = QStringLiteral("  ·  %1°N, %2°E")
                         .arg(poi->latitude, 0, 'f', 2)
                         .arg(poi->longitude, 0, 'f', 2);
        }
        QStringList extras;
        if (!poi->ticket.empty()) extras << QStringLiteral("🎫 %1").arg(toQt(poi->ticket));
        if (!poi->hours.empty()) extras << QStringLiteral("🕒 %1").arg(toQt(poi->hours));
        if (!poi->summary.empty()) {
            QString s = toQt(poi->summary).simplified();
            if (s.size() > 72) s = s.left(72) + QStringLiteral("…");
            extras << s;
        } else if (!poi->tags.empty()) {
            QString t = toQt(poi->tags);
            t.replace(QLatin1Char(';'), QStringLiteral(" · "));
            extras << QStringLiteral("标签：%1").arg(t);
        }
        previewLine = extras.join(QStringLiteral("  |  "));
    }
    spotCardMeta_->setText(QStringLiteral("%1  ·  %2  ·  推荐分 %3%4")
                               .arg(cat, region, score, geoTxt));
    if (spotCardSummary_ != nullptr) {
        spotCardSummary_->setText(previewLine);
        spotCardSummary_->setVisible(!previewLine.isEmpty());
    }
    if (spotDetailBtn_ != nullptr) {
        spotDetailBtn_->setEnabled(currentSpotUid_ >= 0);
    }
    spotCardRating_->setText(QStringLiteral("★ %1").arg(rating));
    spotCardHeat_->setText(QStringLiteral("🔥 %1").arg(heat));
    if (spotFavBtn_ && row < recommendUids_.size()) {
        const bool fav = (currentUserId_ > 0) && users_.isFavorite(currentUserId_, recommendUids_[row]);
        spotFavBtn_->setText(fav ? QStringLiteral("♥ 已收藏") : QStringLiteral("♡ 收藏景点"));
    }
    motion::fadeIn(spotCardTitle_);
}

void MemberBMainWindow::onRecommend() {
    if (!catalogReady_) {
        setRecommendStatus(QStringLiteral("景点目录未载入，无法推荐"));
        return;
    }
    // 兴趣框里输「上海」本意多半是按地区找景点：先按地区解释，再从兴趣标签里剔除，
    // 避免地名被当成兴趣词，把榜单拉到同一条街上（此前「上海」只剩迪士尼系）。
    QString regionWord;
    const bool autoRegion = applyRegionKeyword(&regionWord);
    const int k = recommendKSpin_->value();
    const ts::RecommendAlgo algo =
        static_cast<ts::RecommendAlgo>(recommendAlgoCombo_->currentData().toInt());
    const ts::UserInterest interest = currentInterest();
    const QString regionFilter = regionFilterOf(recommendProvinceCombo_, recommendCityCombo_);

    ts::AlgoStats stats;
    const ts::ArrayList<ts::RecommendItem> items = recommend_.recommend(k, interest, algo, &stats);

    fillRecommendTable(items);
    motion::fadeInView(recommendTable_);
    // 不必重排全表 —— 这正是课程要求的「推荐结果随数据变化动态变化」。
    recommend_.rebuildIndex(interest);

    QString text = QStringLiteral("算法：%1\n候选 %2 条，比较 %3 次，耗时 %4 μs\n"
                                  "索引堆已就绪，规模 %5 项（供动态更新使用）")
                       .arg(QString::fromUtf8(ts::recommendAlgoName(algo)))
                       .arg(stats.candidates)
                       .arg(stats.compared)
                       .arg(stats.micros, 0, 'f', 1)
                       .arg(recommend_.indexSize());
    if (autoRegion) {
        text = QStringLiteral("「%1」已按地区理解：兴趣条件转为地区筛选\n").arg(regionWord) + text;
    }
    text += QStringLiteral("\n地区筛选：%1")
                .arg(regionFilter.isEmpty()
                         ? QStringLiteral("全部地区（%1 个候选）").arg(catalog_.size())
                         : QStringLiteral("%1（%2 / %3 个候选）")
                               .arg(regionFilter)
                               .arg(recommend_.candidateCount())
                               .arg(catalog_.size()));
    if (items.size() == 0) {
        text += QStringLiteral("\n该地区暂无可用景点，请放宽地区或降低筛选条件");
    }
    if (recommend_.crossCheckTopK(k, interest) == 0) {
        text += QStringLiteral("\n三种算法结果一致（crossCheck = 0）");
    } else {
        text += QStringLiteral("\n警告：三种算法结果不一致");
    }
    setRecommendStatus(text);
    if (currentUserId_ > 0 && !recommendUids_.isEmpty()) {
        // 保持原有行为：刷新推荐时把首条记入内存足迹（用于演示与界面一致性），
        // 但这类自动产生的足迹不写服务器——服务器足迹只由真实点击产生，
        // 避免每刷新一次就产生一条噪声记录。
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
    fillRecommendTable(items, uid);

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
    motion::showToast(this,
                      QStringLiteral("🔥 热度 +100（%1 → %2），索引堆即时重排")
                          .arg(newHeat - 100.0, 0, 'f', 0)
                          .arg(newHeat, 0, 'f', 0),
                      motion::ToastTone::Success, 2200);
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
    const bool willFavorite = !users_.isFavorite(currentUserId_, uid);
    if (session_ != nullptr) {
        // 走 session：统一同步服务器 + 原子落盘 + 广播，个人中心与账号表同步刷新
        QString favError;
        if (!session_->toggleFavorite(uid, &favError) && !favError.isEmpty()) {
            setRecommendStatus(favError);
            updateSpotlightCard(row);
            refreshUserTable();
            return;
        }
    } else {
        if (willFavorite) {
            users_.addFavorite(currentUserId_, uid);
        } else {
            users_.removeFavorite(currentUserId_, uid);
        }
        syncFavoriteToServer(currentUserId_, uid, willFavorite);
    }
    setRecommendStatus(willFavorite ? QStringLiteral("已收藏景点：%1").arg(currentSpotName_)
                                    : QStringLiteral("已取消收藏：%1").arg(currentSpotName_));
    motion::showToast(this,
                      willFavorite ? QStringLiteral("♥ 已收藏景点：%1").arg(currentSpotName_)
                                   : QStringLiteral("已取消收藏：%1").arg(currentSpotName_),
                      willFavorite ? motion::ToastTone::Success : motion::ToastTone::Info, 2000);
    updateSpotlightCard(row);
    refreshUserTable();
}

void MemberBMainWindow::onRecommendRowClicked(int row, int col) {
    Q_UNUSED(col);
    if (row < 0 || row >= recommendTable_->rowCount()) return;
    recommendTable_->selectRow(row);
    updateSpotlightCard(row);
    if (row >= recommendUids_.size() || currentUserId_ <= 0) return;
    if (session_ != nullptr) {
        session_->recordVisit(recommendUids_[row], nullptr);
    } else {
        users_.recordVisit(currentUserId_, recommendUids_[row]);
        syncVisitToServer(currentUserId_, recommendUids_[row]);
    }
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
    layout->setSpacing(14);

    // -----------------------------------------------------------------------
    // 左侧：现代卡片式筛选工作台（支持滚动，绝不横向溢出裁切）
    // -----------------------------------------------------------------------
    auto* leftScroll = new QScrollArea(page);
    leftScroll->setWidgetResizable(true);
    leftScroll->setFrameShape(QFrame::NoFrame);
    leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    leftScroll->setFixedWidth(366);
    leftScroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background:transparent; border:none; }"
        "QScrollArea > QWidget > QWidget { background:transparent; }"));

    auto* leftCard = new QFrame();
    leftCard->setObjectName(QStringLiteral("QueryFilterCard"));
    leftCard->setMaximumWidth(352);
    leftCard->setStyleSheet(surfaceCardStyle(QStringLiteral("QueryFilterCard"), 16));
    applyCardShadow(leftCard, 22, 6, 18);

    auto* leftVBox = new QVBoxLayout(leftCard);
    leftVBox->setContentsMargins(16, 15, 16, 15);
    leftVBox->setSpacing(9);

    auto* filterHead = new QHBoxLayout();
    auto* filterTitle = new QLabel(QStringLiteral("🔍 景点精准检索"), leftCard);
    filterTitle->setStyleSheet(QStringLiteral(
        "color:%1; font-size:15px; font-weight:800; background:transparent; border:none;")
                                   .arg(QString::fromUtf8(ink::kTitle)));
    auto* resetBtn = new QPushButton(QStringLiteral("↺ 重置"), leftCard);
    resetBtn->setCursor(Qt::PointingHandCursor);
    resetBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:transparent; color:%1; border:1px solid %2; border-radius:8px; "
        "padding:3px 10px; font-size:11.5px; font-weight:600; }"
        "QPushButton:hover { background:%3; color:%4; border-color:#93C5FD; }")
                                .arg(QString::fromUtf8(ink::kMuted), QString::fromUtf8(line::kHair),
                                     QString::fromUtf8(brand::kSoft), QString::fromUtf8(brand::kDeep)));
    filterHead->addWidget(filterTitle);
    filterHead->addStretch(1);
    filterHead->addWidget(resetBtn);
    leftVBox->addLayout(filterHead);

    // 1. 多关键字实时搜索框（带 220ms 防抖自动检索 + 一键清空）
    queryDebounceTimer_ = new QTimer(this);
    queryDebounceTimer_->setSingleShot(true);
    queryDebounceTimer_->setInterval(220);
    connect(queryDebounceTimer_, &QTimer::timeout, this, &MemberBMainWindow::onQuery);

    auto* searchRow = new QHBoxLayout();
    searchRow->setSpacing(6);
    queryKeywordInput_ = new QLineEdit(QStringLiteral("山"), leftCard);
    queryKeywordInput_->setClearButtonEnabled(true);
    queryKeywordInput_->setMinimumHeight(38);
    queryKeywordInput_->setPlaceholderText(QStringLiteral("输入景点关键字，空格分隔多词..."));
    queryKeywordInput_->setToolTip(QStringLiteral("多个关键字用空格分隔，彼此是「与」关系；输入时自动防抖检索"));
    auto* queryBtn = new QPushButton(QStringLiteral("搜索"), leftCard);
    queryBtn->setMinimumHeight(38);
    queryBtn->setFixedWidth(68);
    queryBtn->setCursor(Qt::PointingHandCursor);
    searchRow->addWidget(queryKeywordInput_, 1);
    searchRow->addWidget(queryBtn);
    leftVBox->addLayout(searchRow);

    // 1.5 在结果中继续查询（严格基于上一轮结果集 UID 交集叠加检索）
    auto* lockRow = new QHBoxLayout();
    lockRow->setSpacing(6);
    queryInResultCheck_ = new QCheckBox(QStringLiteral("在结果中继续查询"), leftCard);
    queryInResultCheck_->setToolTip(QStringLiteral(
        "勾选后锁定当前命中集合，再输入新关键字点「搜索」会在该子集内继续缩小范围"));
    queryInResultCheck_->setStyleSheet(QStringLiteral(
        "QCheckBox { font-size:11.5px; font-weight:600; color:%1; background:transparent; }")
                                           .arg(QString::fromUtf8(ink::kBody)));
    queryLockBadge_ = new QLabel(QStringLiteral("未锁定"), leftCard);
    queryLockBadge_->setStyleSheet(QStringLiteral(
        "QLabel { background:%1; color:%2; border-radius:8px; padding:1px 7px; font-size:10.5px; "
        "font-weight:700; }")
                                       .arg(QString::fromUtf8(bg::kSunken),
                                            QString::fromUtf8(ink::kMuted)));
    queryClearLockBtn_ = new QPushButton(QStringLiteral("解锁"), leftCard);
    queryClearLockBtn_->setCursor(Qt::PointingHandCursor);
    queryClearLockBtn_->setVisible(false);
    queryClearLockBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:transparent; border:1px solid %1; border-radius:8px; "
        "padding:1px 8px; font-size:10.5px; color:%2; }"
        "QPushButton:hover { border-color:%3; color:%3; }")
                                          .arg(QString::fromUtf8(line::kHair),
                                               QString::fromUtf8(ink::kMuted),
                                               QString::fromUtf8(brand::kMain)));
    lockRow->addWidget(queryInResultCheck_);
    lockRow->addWidget(queryLockBadge_);
    lockRow->addStretch(1);
    lockRow->addWidget(queryClearLockBtn_);
    leftVBox->addLayout(lockRow);

    // 2. Trie 前缀实时联想（提升到搜索栏正下方，随打随点直达）
    auto* autoWrap = new QFrame(leftCard);
    autoWrap->setObjectName(QStringLiteral("TrieSuggestBox"));
    autoWrap->setStyleSheet(QStringLiteral(
        "QFrame#TrieSuggestBox { background:%1; border:1px solid %2; border-radius:12px; }")
                                .arg(QString::fromUtf8(bg::kSunken), QString::fromUtf8(line::kHair)));
    auto* autoLayout = new QVBoxLayout(autoWrap);
    autoLayout->setContentsMargins(10, 8, 10, 8);
    autoLayout->setSpacing(6);
    auto* autoCap = new QLabel(QStringLiteral("⚡ Trie 名称前缀联想（点击直达）"), autoWrap);
    autoCap->setStyleSheet(QStringLiteral(
        "color:%1; font-size:11px; font-weight:700; background:transparent; border:none;")
                               .arg(QString::fromUtf8(brand::kDeep)));
    autoLayout->addWidget(autoCap);
    autocompleteInput_ = new QLineEdit(autoWrap);
    autocompleteInput_->setClearButtonEnabled(true);
    autocompleteInput_->setMinimumHeight(32);
    autocompleteInput_->setPlaceholderText(QStringLiteral("输入首字实时联想，如「故」「西」「黄」"));
    autoLayout->addWidget(autocompleteInput_);
    autocompleteList_ = new QListWidget(autoWrap);
    // 逐字联想：结果要跟手，不做载入淡入
    autocompleteList_->setProperty("noMotion", true);
    autocompleteList_->setMaximumHeight(74);
    autocompleteList_->setStyleSheet(QStringLiteral(
        "QListWidget { background:%1; border:1px solid %2; border-radius:8px; padding:2px; font-size:12px; }"
        "QListWidget::item { padding:5px 8px; border-radius:6px; }"
        "QListWidget::item:hover { background:#EFF6FF; color:#1D4ED8; }"
        "QListWidget::item:selected { background:#2A5BF7; color:#FFFFFF; }")
                                         .arg(QString::fromUtf8(bg::kSurface),
                                              QString::fromUtf8(line::kHair)));
    autoLayout->addWidget(autocompleteList_);
    leftVBox->addWidget(autoWrap);

    // 3. 快捷类别胶囊（4 列精炼短标签，零裁切，双向联动类别下拉框）
    leftVBox->addWidget(makeSectionCaption(QStringLiteral("快捷景点类别"), leftCard));
    auto* catGrid = new QGridLayout();
    catGrid->setSpacing(6);
    queryQuickCatBtns_.clear();
    const QString compactPillQss = QStringLiteral(
        "QPushButton { background:%1; color:%2; border:1px solid %3; border-radius:10px; "
        "padding:4px 4px; font-size:11.5px; font-weight:600; }"
        "QPushButton:hover { background:#E6EEFE; color:%4; border-color:#93C5FD; }"
        "QPushButton:checked { background:%5; color:#FFFFFF; border-color:%5; font-weight:700; }")
        .arg(QString::fromUtf8(bg::kSunken), QString::fromUtf8(ink::kBody),
             QString::fromUtf8(line::kHair), QString::fromUtf8(brand::kDeep),
             QString::fromUtf8(brand::kMain));
    struct CatPillSpec { const char* label; const char* value; };
    const CatPillSpec quickCats[] = {
        {"全部", ""},         {"名山", "名山峡谷"},
        {"古迹", "历史古迹"}, {"湖泊", "湖泊水景"},
        {"古镇", "古镇古街"}, {"乐园", "主题游乐园"},
        {"博物馆", "博物馆"}, {"地标", "城市地标"},
    };
    for (int i = 0; i < 8; ++i) {
        const QString catVal = QString::fromUtf8(quickCats[i].value);
        auto* btn = new QPushButton(QString::fromUtf8(quickCats[i].label), leftCard);
        btn->setCheckable(true);
        btn->setChecked(i == 0);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setMinimumHeight(30);
        btn->setMinimumWidth(0);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btn->setProperty("catValue", catVal);
        btn->setToolTip(catVal.isEmpty() ? QStringLiteral("显示全部类别景点") : catVal);
        btn->setStyleSheet(compactPillQss);
        connect(btn, &QPushButton::clicked, this, [this, catVal]() {
            const QSignalBlocker cb(queryCategoryCombo_);
            if (catVal.isEmpty()) {
                queryCategoryCombo_->setCurrentIndex(0);
            } else {
                const int idx = queryCategoryCombo_->findText(catVal);
                if (idx >= 0) {
                    queryCategoryCombo_->setCurrentIndex(idx);
                } else {
                    queryCategoryCombo_->setEditText(catVal);
                }
            }
            syncQueryQuickPills();
            onQuery();
        });
        queryQuickCatBtns_.append(btn);
        catGrid->addWidget(btn, i / 4, i % 4);
    }
    leftVBox->addLayout(catGrid);

    // 4. 地区分类（省 → 市 级联，充足宽度不截断）
    leftVBox->addWidget(makeSectionCaption(QStringLiteral("地区分类（省 / 市级联）"), leftCard));
    queryProvinceCombo_ = new QComboBox(leftCard);
    queryProvinceCombo_->setMinimumHeight(34);
    queryProvinceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    queryProvinceCombo_->setMinimumContentsLength(6);
    queryProvinceCombo_->setToolTip(QStringLiteral("先按省份分类；悬停可查看该省景点数"));
    queryCityCombo_ = new QComboBox(leftCard);
    queryCityCombo_->setMinimumHeight(34);
    queryCityCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    queryCityCombo_->setMinimumContentsLength(4);
    queryCityCombo_->setToolTip(QStringLiteral("省内有多个城市时可再收窄到市"));
    auto* queryRegionRow = new QHBoxLayout();
    queryRegionRow->setSpacing(8);
    queryRegionRow->addWidget(queryProvinceCombo_, 3);
    queryRegionRow->addWidget(queryCityCombo_, 2);
    leftVBox->addLayout(queryRegionRow);
    fillRegionCombos(queryProvinceCombo_, queryCityCombo_);

    // 5. 快捷评分门槛胶囊
    leftVBox->addWidget(makeSectionCaption(QStringLiteral("评分门槛"), leftCard));
    auto* ratingPillRow = new QHBoxLayout();
    ratingPillRow->setSpacing(6);
    queryQuickRatingBtns_.clear();
    struct RatingOpt { const char* label; double val; };
    const RatingOpt rOpts[] = {{"不限", 0.0}, {"4.5+", 4.5}, {"4.7+", 4.7}, {"4.8+", 4.8}};
    for (int i = 0; i < 4; ++i) {
        auto* rb = new QPushButton(QString::fromUtf8(rOpts[i].label), leftCard);
        rb->setCheckable(true);
        rb->setChecked(i == 0);
        rb->setCursor(Qt::PointingHandCursor);
        rb->setMinimumHeight(30);
        rb->setMinimumWidth(0);
        rb->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        rb->setProperty("minRating", rOpts[i].val);
        rb->setStyleSheet(compactPillQss);
        const double val = rOpts[i].val;
        connect(rb, &QPushButton::clicked, this, [this, val]() {
            const QSignalBlocker sb(queryMinRatingSpin_);
            queryMinRatingSpin_->setValue(val);
            syncQueryQuickPills();
            onQuery();
        });
        queryQuickRatingBtns_.append(rb);
        ratingPillRow->addWidget(rb, 1);
    }
    leftVBox->addLayout(ratingPillRow);

    // 6. 可平滑展开/收起的高级筛选抽屉（默认收起保持首屏极简清爽，点击 320ms 平滑展开）
    queryAdvancedToggleBtn_ = new QPushButton(QStringLiteral("⚙ 高级筛选（类别 / 票价 / 标签 / 算法）  ▸"), leftCard);
    queryAdvancedToggleBtn_->setCheckable(true);
    queryAdvancedToggleBtn_->setChecked(false);
    queryAdvancedToggleBtn_->setCursor(Qt::PointingHandCursor);
    queryAdvancedToggleBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:%1; color:%2; border:1px solid %3; border-radius:10px; "
        "padding:7px 12px; font-size:11.5px; font-weight:700; text-align:left; }"
        "QPushButton:hover { background:#E6EEFE; color:%4; border-color:#93C5FD; }"
        "QPushButton:checked { background:%5; color:%4; border-color:#93C5FD; }")
                                               .arg(QString::fromUtf8(bg::kSunken),
                                                    QString::fromUtf8(ink::kBody),
                                                    QString::fromUtf8(line::kHair),
                                                    QString::fromUtf8(brand::kDeep),
                                                    QString::fromUtf8(brand::kSoft)));
    leftVBox->addWidget(queryAdvancedToggleBtn_);

    queryAdvancedPanel_ = new QWidget(leftCard);
    auto* advLayout = new QVBoxLayout(queryAdvancedPanel_);
    advLayout->setContentsMargins(2, 2, 2, 4);
    advLayout->setSpacing(8);

    // 更多类别 + 标签
    auto* catTagRow = new QHBoxLayout();
    catTagRow->setSpacing(8);
    auto* catCol = new QVBoxLayout();
    catCol->setSpacing(3);
    catCol->addWidget(makeSectionCaption(QStringLiteral("全部类别"), queryAdvancedPanel_));
    queryCategoryCombo_ = new QComboBox(queryAdvancedPanel_);
    queryCategoryCombo_->setEditable(true);
    queryCategoryCombo_->setMinimumHeight(32);
    queryCategoryCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    queryCategoryCombo_->setMinimumContentsLength(6);
    queryCategoryCombo_->addItem(QStringLiteral(""));
    if (catalogReady_) {
        const ts::ArrayList<std::pair<std::string, int>> top = queryEngine_.categoryTopK(24);
        for (int i = 0; i < top.size(); ++i) {
            queryCategoryCombo_->addItem(toQt(top[i].first), QString::number(top[i].second));
        }
    }
    queryCategoryCombo_->setToolTip(QStringLiteral("类别二次筛选（支持全部 24 类或输入自定义类别）"));
    catCol->addWidget(queryCategoryCombo_);

    auto* tagCol = new QVBoxLayout();
    tagCol->setSpacing(3);
    tagCol->addWidget(makeSectionCaption(QStringLiteral("标签筛选"), queryAdvancedPanel_));
    queryTagInput_ = new QLineEdit(queryAdvancedPanel_);
    queryTagInput_->setClearButtonEnabled(true);
    queryTagInput_->setMinimumHeight(32);
    queryTagInput_->setPlaceholderText(QStringLiteral("如：5A"));
    tagCol->addWidget(queryTagInput_);
    catTagRow->addLayout(catCol, 3);
    catTagRow->addLayout(tagCol, 2);
    advLayout->addLayout(catTagRow);

    // 最低评分 + 最高票价
    auto* numRow = new QHBoxLayout();
    numRow->setSpacing(8);
    auto* minRCol = new QVBoxLayout();
    minRCol->setSpacing(3);
    minRCol->addWidget(makeSectionCaption(QStringLiteral("最低评分"), queryAdvancedPanel_));
    queryMinRatingSpin_ = new QDoubleSpinBox(queryAdvancedPanel_);
    queryMinRatingSpin_->setRange(0.0, 5.0);
    queryMinRatingSpin_->setSingleStep(0.1);
    queryMinRatingSpin_->setValue(0.0);
    queryMinRatingSpin_->setMinimumHeight(32);
    minRCol->addWidget(queryMinRatingSpin_);

    auto* maxTCol = new QVBoxLayout();
    maxTCol->setSpacing(3);
    maxTCol->addWidget(makeSectionCaption(QStringLiteral("最高票价（元）"), queryAdvancedPanel_));
    queryMaxTicketSpin_ = new QDoubleSpinBox(queryAdvancedPanel_);
    queryMaxTicketSpin_->setRange(-1.0, 9999.0);
    queryMaxTicketSpin_->setDecimals(0);
    queryMaxTicketSpin_->setValue(-1.0);
    queryMaxTicketSpin_->setSpecialValueText(QStringLiteral("不限"));
    queryMaxTicketSpin_->setMinimumHeight(32);
    maxTCol->addWidget(queryMaxTicketSpin_);
    numRow->addLayout(minRCol, 1);
    numRow->addLayout(maxTCol, 1);
    advLayout->addLayout(numRow);

    // 返回上限 + 查询模式
    auto* modeRow = new QHBoxLayout();
    modeRow->setSpacing(8);
    auto* limCol = new QVBoxLayout();
    limCol->setSpacing(3);
    limCol->addWidget(makeSectionCaption(QStringLiteral("返回上限"), queryAdvancedPanel_));
    queryLimitSpin_ = new QSpinBox(queryAdvancedPanel_);
    queryLimitSpin_->setRange(0, 500);
    queryLimitSpin_->setValue(30);
    queryLimitSpin_->setSpecialValueText(QStringLiteral("不限制"));
    queryLimitSpin_->setMinimumHeight(32);
    limCol->addWidget(queryLimitSpin_);

    auto* modeCol = new QVBoxLayout();
    modeCol->setSpacing(3);
    modeCol->addWidget(makeSectionCaption(QStringLiteral("检索引擎模式"), queryAdvancedPanel_));
    queryModeCombo_ = new QComboBox(queryAdvancedPanel_);
    queryModeCombo_->setMinimumHeight(32);
    queryModeCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    queryModeCombo_->setMinimumContentsLength(8);
    queryModeCombo_->addItem(QStringLiteral("索引查询（Trie+倒排）"),
                             static_cast<int>(ts::QueryMode::Indexed));
    queryModeCombo_->addItem(QStringLiteral("线性扫描（对照组）"),
                             static_cast<int>(ts::QueryMode::LinearScan));
    modeCol->addWidget(queryModeCombo_);
    modeRow->addLayout(limCol, 2);
    modeRow->addLayout(modeCol, 3);
    advLayout->addLayout(modeRow);

    // 丝滑动画开关（继承 QCheckBox，语义完全兼容）
    queryRequireHoursCheck_ = new motion::ToggleSwitch(
        QStringLiteral("只保留含开放时间的景点"), queryAdvancedPanel_);
    advLayout->addWidget(queryRequireHoursCheck_);

    queryAdvancedPanel_->setVisible(false);
    leftVBox->addWidget(queryAdvancedPanel_);
    connect(queryAdvancedToggleBtn_, &QPushButton::toggled, this, [this](bool on) {
        queryAdvancedToggleBtn_->setText(
            on ? QStringLiteral("⚙ 高级筛选（类别 / 票价 / 标签 / 算法）  ▾")
               : QStringLiteral("⚙ 高级筛选（类别 / 票价 / 标签 / 算法）  ▸"));
        motion::setExpanded(queryAdvancedPanel_, on);
    });

    // 索引性能遥测卡
    queryStatsLabel_ = new QLabel(QStringLiteral("等待查询"), leftCard);
    queryStatsLabel_->setWordWrap(true);
    queryStatsLabel_->setStyleSheet(QStringLiteral(
        "background:%1; border:1px solid %2; border-radius:10px; padding:9px 11px; "
        "color:%3; font-size:11px; line-height:1.45;")
                                        .arg(QString::fromUtf8(bg::kSunken),
                                             QString::fromUtf8(line::kHair),
                                             QString::fromUtf8(ink::kMuted)));
    leftVBox->addWidget(queryStatsLabel_);
    leftVBox->addStretch(1);

    leftScroll->setWidget(leftCard);
    layout->addWidget(leftScroll);

    // -----------------------------------------------------------------------
    // 右侧：深海极光景点焦点卡 + 现代分段排序栏 + 浮起结果列表卡
    // -----------------------------------------------------------------------
    auto* rightPanel = new QWidget();
    auto* rightVBox = new QVBoxLayout(rightPanel);
    rightVBox->setContentsMargins(0, 0, 0, 0);
    rightVBox->setSpacing(12);

    // 1. 选中景点深海极光焦点卡
    auto* detailCard = new GradientPanel(GradientPanel::Surface::Hero, rightPanel);
    detailCard->setObjectName(QStringLiteral("QueryDetailCard"));
    applyCardShadow(detailCard, 26, 8, 26);
    auto* dcLayout = new QHBoxLayout(detailCard);
    dcLayout->setContentsMargins(22, 16, 22, 16);
    dcLayout->setSpacing(16);

    auto* dcLeftCol = new QVBoxLayout();
    dcLeftCol->setSpacing(6);

    // 顶排玻璃徽章：类别 / 地区 / 门票 / 开放时间
    auto* badgeRow = new QHBoxLayout();
    badgeRow->setSpacing(6);
    queryDetailCatBadge_ = new QLabel(QStringLiteral("景点"), detailCard);
    queryDetailCatBadge_->setStyleSheet(heroGlassPillStyle(QStringLiteral("#FFFFFF"), QStringLiteral("rgba(56,189,248,0.28)")));
    queryDetailRegionBadge_ = new QLabel(QStringLiteral("📍 地区"), detailCard);
    queryDetailRegionBadge_->setStyleSheet(heroGlassPillStyle());
    queryDetailTicketBadge_ = new QLabel(QStringLiteral("🎫 门票"), detailCard);
    queryDetailTicketBadge_->setStyleSheet(heroGlassPillStyle());
    queryDetailHoursBadge_ = new QLabel(QStringLiteral("🕒 开放时间"), detailCard);
    queryDetailHoursBadge_->setStyleSheet(heroGlassPillStyle());
    badgeRow->addWidget(queryDetailCatBadge_);
    badgeRow->addWidget(queryDetailRegionBadge_);
    badgeRow->addWidget(queryDetailTicketBadge_);
    badgeRow->addWidget(queryDetailHoursBadge_);
    badgeRow->addStretch(1);
    dcLeftCol->addLayout(badgeRow);

    queryDetailTitle_ = new QLabel(QStringLiteral("点击下方景点查看完整票价与开放时间"), detailCard);
    queryDetailTitle_->setStyleSheet(QStringLiteral(
        "font-size:19px; font-weight:800; color:#FFFFFF; border:none; background:transparent;"));
    queryDetailInfo_ = new QLabel(QStringLiteral("支持输入即时防抖检索、Trie 前缀点击直达与多维度流畅排序"), detailCard);
    queryDetailInfo_->setWordWrap(true);
    queryDetailInfo_->setStyleSheet(QStringLiteral(
        "font-size:12px; color:#DBEAFE; border:none; background:transparent;"));
    dcLeftCol->addWidget(queryDetailTitle_);
    dcLeftCol->addWidget(queryDetailInfo_);
    dcLayout->addLayout(dcLeftCol, 1);

    // 右侧指标 + 动作按钮簇
    auto* dcRightCol = new QVBoxLayout();
    dcRightCol->setSpacing(8);
    dcRightCol->setAlignment(Qt::AlignVCenter | Qt::AlignRight);

    auto* metricRow = new QHBoxLayout();
    metricRow->setSpacing(8);
    queryDetailRatingBadge_ = new QLabel(QStringLiteral("★ --"), detailCard);
    queryDetailRatingBadge_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.16); color:#FDE047; padding:5px 12px; "
        "border-radius:10px; font-size:14.5px; font-weight:800; border:1px solid rgba(255,255,255,0.22);"));
    queryDetailHeatBadge_ = new QLabel(QStringLiteral("🔥 --"), detailCard);
    queryDetailHeatBadge_->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.16); color:#FFFFFF; padding:5px 11px; "
        "border-radius:10px; font-size:12.5px; font-weight:700; border:1px solid rgba(255,255,255,0.22);"));
    metricRow->addStretch(1);
    metricRow->addWidget(queryDetailRatingBadge_);
    metricRow->addWidget(queryDetailHeatBadge_);
    dcRightCol->addLayout(metricRow);

    auto* actRow = new QHBoxLayout();
    actRow->setSpacing(8);
    queryDetailMoreBtn_ = new QPushButton(QStringLiteral("📄 查看全部信息"), detailCard);
    queryDetailMoreBtn_->setCursor(Qt::PointingHandCursor);
    queryDetailMoreBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(56,189,248,0.24); color:#FFFFFF; border:1px solid rgba(186,230,253,0.45); "
        "border-radius:10px; padding:6px 13px; font-size:12.5px; font-weight:700; }"
        "QPushButton:hover { background:rgba(56,189,248,0.38); }"
        "QPushButton:disabled { opacity:0.5; }"));
    queryFavBtn_ = new QPushButton(QStringLiteral("♡ 收藏"), detailCard);
    queryFavBtn_->setCursor(Qt::PointingHandCursor);
    queryFavBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:rgba(255,255,255,0.18); color:#FFFFFF; border:1px solid rgba(255,255,255,0.36); "
        "border-radius:10px; padding:6px 14px; font-size:12.5px; font-weight:700; }"
        "QPushButton:hover { background:rgba(255,255,255,0.30); }"));
    auto* qNavBtn = new QPushButton(QStringLiteral("去地图导航 →"), detailCard);
    qNavBtn->setCursor(Qt::PointingHandCursor);
    qNavBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#FFFFFF; color:#1D4ED8; border:none; "
        "border-radius:10px; padding:7px 16px; font-size:12.5px; font-weight:800; }"
        "QPushButton:hover { background:#EFF6FF; }"));
    actRow->addStretch(1);
    actRow->addWidget(queryDetailMoreBtn_);
    actRow->addWidget(queryFavBtn_);
    actRow->addWidget(qNavBtn);
    dcRightCol->addLayout(actRow);

    dcLayout->addLayout(dcRightCol);
    rightVBox->addWidget(detailCard);

    // 2. 检索结果卡片（内含顶部计数胶囊 + 4 档分段排序条 + 精致列表）
    auto* resultCard = new QFrame(rightPanel);
    resultCard->setObjectName(QStringLiteral("QueryResultCard"));
    resultCard->setStyleSheet(surfaceCardStyle(QStringLiteral("QueryResultCard"), 16));
    applyCardShadow(resultCard, 22, 6, 18);
    auto* rightLayout = new QVBoxLayout(resultCard);
    rightLayout->setContentsMargins(16, 14, 16, 14);
    rightLayout->setSpacing(10);

    auto* toolbarRow = new QHBoxLayout();
    toolbarRow->setSpacing(10);
    auto* resTitle = new QLabel(QStringLiteral("检索结果"), resultCard);
    resTitle->setStyleSheet(QStringLiteral(
        "color:%1; font-size:14.5px; font-weight:800; background:transparent; border:none;")
                                .arg(QString::fromUtf8(ink::kTitle)));
    queryResultBadge_ = new QLabel(QStringLiteral("等待检索"), resultCard);
    queryResultBadge_->setStyleSheet(QStringLiteral(
        "background:%1; color:%2; padding:3px 10px; border-radius:999px; "
        "font-size:11.5px; font-weight:700; border:none;")
                                         .arg(QString::fromUtf8(brand::kSoft),
                                              QString::fromUtf8(brand::kDeep)));
    toolbarRow->addWidget(resTitle);
    toolbarRow->addWidget(queryResultBadge_);
    toolbarRow->addStretch(1);

    // 分段排序控件（综合相关 | 评分优先 | 热度优先 | 低价优先）
    auto* sortLabel = new QLabel(QStringLiteral("排序："), resultCard);
    sortLabel->setStyleSheet(QStringLiteral(
        "color:%1; font-size:12px; font-weight:600; background:transparent; border:none;")
                                 .arg(QString::fromUtf8(ink::kMuted)));
    toolbarRow->addWidget(sortLabel);

    auto* sortTrack = new QFrame(resultCard);
    sortTrack->setObjectName(QStringLiteral("QuerySortTrack"));
    sortTrack->setStyleSheet(QStringLiteral(
        "QFrame#QuerySortTrack { background:%1; border:1px solid %2; border-radius:11px; }")
                                 .arg(QString::fromUtf8(bg::kSunken), QString::fromUtf8(line::kHair)));
    auto* sortTrackLayout = new QHBoxLayout(sortTrack);
    sortTrackLayout->setContentsMargins(3, 3, 3, 3);
    sortTrackLayout->setSpacing(2);

    querySortBtns_.clear();
    const QString sortQss = segmentedSortPillStyle();
    const QStringList sortNames = {
        QStringLiteral("综合相关"),
        QStringLiteral("★ 评分优先"),
        QStringLiteral("🔥 热度优先"),
        QStringLiteral("🎫 低价优先"),
    };
    for (int i = 0; i < sortNames.size(); ++i) {
        auto* sb = new QPushButton(sortNames[i], sortTrack);
        sb->setCheckable(true);
        sb->setChecked(i == querySortMode_);
        sb->setCursor(Qt::PointingHandCursor);
        sb->setStyleSheet(sortQss);
        connect(sb, &QPushButton::clicked, this, [this, i]() {
            if (querySortMode_ == i) {
                querySortBtns_[i]->setChecked(true);
                return;
            }
            querySortMode_ = i;
            for (int j = 0; j < querySortBtns_.size(); ++j) {
                querySortBtns_[j]->setChecked(j == i);
            }
            renderQueryTable();
            motion::fadeInView(queryTable_);
        });
        querySortBtns_.append(sb);
        sortTrackLayout->addWidget(sb);
    }
    toolbarRow->addWidget(sortTrack);
    rightLayout->addLayout(toolbarRow);

    queryTable_ = new QTableWidget(0, 7, resultCard);
    setReadOnlyTable(queryTable_,
                     {QStringLiteral("#"), QStringLiteral("名称"), QStringLiteral("类别"),
                      QStringLiteral("地区"), QStringLiteral("评分"), QStringLiteral("热度"),
                      QStringLiteral("标签")});
    queryTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    queryTable_->setColumnWidth(0, 52);
    queryTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    queryTable_->setColumnWidth(2, 108);
    queryTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    queryTable_->setColumnWidth(3, 118);
    queryTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    queryTable_->setColumnWidth(4, 82);
    queryTable_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
    queryTable_->setColumnWidth(5, 86);
    rightLayout->addWidget(queryTable_, 1);
    rightVBox->addWidget(resultCard, 1);
    layout->addWidget(rightPanel, 1);

    // ---- 流畅的响应式信号接线 ----
    connect(queryBtn, &QPushButton::clicked, this, &MemberBMainWindow::onQuery);
    connect(resetBtn, &QPushButton::clicked, this, &MemberBMainWindow::onResetQueryFilters);
    connect(queryInResultCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked) {
            lockedQueryUids_ = queryRawUids_;
            queryLockBadge_->setText(QStringLiteral("已锁定 %1 条").arg(lockedQueryUids_.size()));
            queryLockBadge_->setStyleSheet(QStringLiteral(
                "QLabel { background:#DBEAFE; color:#1D4ED8; border-radius:8px; padding:1px 7px; "
                "font-size:10.5px; font-weight:700; }"));
            queryClearLockBtn_->setVisible(true);
            queryDebounceTimer_->stop();
        } else {
            lockedQueryUids_.clear();
            queryLockBadge_->setText(QStringLiteral("未锁定"));
            queryLockBadge_->setStyleSheet(QStringLiteral(
                "QLabel { background:%1; color:%2; border-radius:8px; padding:1px 7px; "
                "font-size:10.5px; font-weight:700; }")
                                               .arg(QString::fromUtf8(bg::kSunken),
                                                    QString::fromUtf8(ink::kMuted)));
            queryClearLockBtn_->setVisible(false);
        }
    });
    connect(queryClearLockBtn_, &QPushButton::clicked, this, [this]() {
        queryInResultCheck_->setChecked(false);
        onQuery();
    });
    connect(queryKeywordInput_, &QLineEdit::returnPressed, this, [this]() {
        queryDebounceTimer_->stop();
        onQuery();
    });
    connect(queryKeywordInput_, &QLineEdit::textEdited, this, [this](const QString&) {
        // 开启「在结果中继续查询」时不自动防抖触发，防止打字过程中把锁定集合误筛空
        if (queryInResultCheck_ != nullptr && queryInResultCheck_->isChecked()) return;
        queryDebounceTimer_->start();
    });
    connect(queryTagInput_, &QLineEdit::returnPressed, this, &MemberBMainWindow::onQuery);
    connect(queryTagInput_, &QLineEdit::textEdited, this, [this](const QString&) {
        if (queryInResultCheck_ != nullptr && queryInResultCheck_->isChecked()) return;
        queryDebounceTimer_->start();
    });
    connect(queryCategoryCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) {
                syncQueryQuickPills();
                onQuery();
            });
    connect(queryMinRatingSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double) {
                syncQueryQuickPills();
                onQuery();
            });
    connect(queryMaxTicketSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double) { onQuery(); });
    connect(queryRequireHoursCheck_, &QCheckBox::toggled, this, [this](bool) { onQuery(); });
    connect(queryLimitSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { onQuery(); });
    connect(queryModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onQuery(); });

    connect(autocompleteInput_, &QLineEdit::textEdited, this,
            &MemberBMainWindow::onAutoComplete);
    connect(autocompleteList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        queryKeywordInput_->setText(item->text());
        {
            const QSignalBlocker catB(queryCategoryCombo_);
            queryCategoryCombo_->setCurrentIndex(0);
        }
        queryTagInput_->clear();
        {
            // 联想直达表示「只想搜这个景点」，地区分类归零，避免残留筛选把结果筛空
            const QSignalBlocker pb(queryProvinceCombo_);
            const QSignalBlocker cb(queryCityCombo_);
            queryProvinceCombo_->setCurrentIndex(0);
            syncCityCombo(queryProvinceCombo_, queryCityCombo_);
        }
        syncQueryQuickPills();
        onQuery();
    });
    connect(queryTable_, &QTableWidget::cellClicked, this,
            &MemberBMainWindow::onQueryRowClicked);
    connect(queryTable_, &QTableWidget::currentCellChanged, this,
            [this](int currentRow, int, int previousRow, int) {
                if (currentRow >= 0 && currentRow != previousRow) {
                    updateQueryDetailCard(currentRow);
                }
            });
    connect(queryTable_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        updateQueryDetailCard(row);
        const ts::PoiCandidate* poi = (currentQuerySpotUid_ >= 0) ? catalog_.byUid(currentQuerySpotUid_) : nullptr;
        if (poi != nullptr) {
            const bool isCampus = toQt(poi->name).contains(QStringLiteral("大学"));
            emit navigateToSiteRequested(toQt(poi->name), toQt(poi->region),
                                         poi->latitude, poi->longitude, isCampus);
        }
    });
    connect(queryDetailMoreBtn_, &QPushButton::clicked, this, [this]() {
        if (currentQuerySpotUid_ >= 0) showSpotFullDetailDialog(currentQuerySpotUid_);
    });
    connect(qNavBtn, &QPushButton::clicked, this, [this]() {
        const ts::PoiCandidate* poi = (currentQuerySpotUid_ >= 0) ? catalog_.byUid(currentQuerySpotUid_) : nullptr;
        if (poi != nullptr) {
            const bool isCampus = toQt(poi->name).contains(QStringLiteral("大学"));
            emit navigateToSiteRequested(toQt(poi->name), toQt(poi->region),
                                         poi->latitude, poi->longitude, isCampus);
        }
    });
    connect(queryFavBtn_, &QPushButton::clicked, this, [this]() {
        const int row = queryTable_->currentRow();
        if (currentUserId_ <= 0) {
            motion::showToast(this, QStringLiteral("请先登录账号后再收藏景点"),
                              motion::ToastTone::Info, 2200);
            return;
        }
        if (row < 0 || row >= queryUids_.size()) return;
        const int uid = queryUids_[row];
        const bool willFavorite = !users_.isFavorite(currentUserId_, uid);
        if (session_ != nullptr) {
            QString favErr;
            if (!session_->toggleFavorite(uid, &favErr) && !favErr.isEmpty()) {
                motion::showToast(this, favErr, motion::ToastTone::Warning, 2600);
                return;
            }
        } else {
            if (willFavorite) {
                users_.addFavorite(currentUserId_, uid);
            } else {
                users_.removeFavorite(currentUserId_, uid);
            }
            syncFavoriteToServer(currentUserId_, uid, willFavorite);
        }
        motion::showToast(this,
                          willFavorite ? QStringLiteral("♥ 已收藏景点：%1").arg(currentQuerySpotName_)
                                       : QStringLiteral("已取消收藏：%1").arg(currentQuerySpotName_),
                          willFavorite ? motion::ToastTone::Success : motion::ToastTone::Info, 2000);
        updateQueryDetailCard(row);
        refreshUserTable();
    });

    return page;
}

void MemberBMainWindow::syncQueryQuickPills() {
    const QString curCat = queryCategoryCombo_ ? queryCategoryCombo_->currentText().trimmed() : QString();
    for (QPushButton* btn : queryQuickCatBtns_) {
        const QString val = btn->property("catValue").toString();
        btn->setChecked(val == curCat);
    }
    const double curMinR = queryMinRatingSpin_ ? queryMinRatingSpin_->value() : 0.0;
    for (QPushButton* btn : queryQuickRatingBtns_) {
        const double val = btn->property("minRating").toDouble();
        btn->setChecked(std::fabs(curMinR - val) < 0.01);
    }
}

void MemberBMainWindow::renderQueryTable() {
    queryUids_ = queryRawUids_;
    if (querySortMode_ != 0 && queryUids_.size() > 1) {
        std::stable_sort(queryUids_.begin(), queryUids_.end(), [this](int aUid, int bUid) {
            const ts::PoiCandidate* a = catalog_.byUid(aUid);
            const ts::PoiCandidate* b = catalog_.byUid(bUid);
            if (!a || !b) return a != nullptr;
            if (querySortMode_ == 1) {
                if (std::fabs(a->rating - b->rating) > 1e-6) return a->rating > b->rating;
                return a->heat > b->heat;
            }
            if (querySortMode_ == 2) {
                if (std::fabs(a->heat - b->heat) > 1e-6) return a->heat > b->heat;
                return a->rating > b->rating;
            }
            if (querySortMode_ == 3) {
                const double pa = parseTicketPriceForSort(a->ticket);
                const double pb = parseTicketPriceForSort(b->ticket);
                if (std::fabs(pa - pb) > 1e-6) return pa < pb;
                return a->rating > b->rating;
            }
            return false;
        });
    }

    queryTable_->setRowCount(0);
    for (int i = 0; i < queryUids_.size(); ++i) {
        const ts::PoiCandidate* poiPtr = catalog_.byUid(queryUids_[i]);
        if (!poiPtr) continue;
        const ts::PoiCandidate& poi = *poiPtr;
        const int row = queryTable_->rowCount();
        queryTable_->insertRow(row);

        auto* idxItem = new QTableWidgetItem(QStringLiteral("#%1").arg(i + 1));
        idxItem->setTextAlignment(Qt::AlignCenter);
        QFont idxFont = idxItem->font();
        idxFont.setBold(true);
        idxItem->setFont(idxFont);
        if (i == 0) idxItem->setForeground(QColor(217, 119, 6));
        else if (i == 1) idxItem->setForeground(QColor(71, 85, 105));
        else if (i == 2) idxItem->setForeground(QColor(180, 83, 9));
        else idxItem->setForeground(QColor(148, 163, 184));
        queryTable_->setItem(row, 0, idxItem);

        auto* nameItem = new QTableWidgetItem(toQt(poi.name));
        QFont nf = nameItem->font();
        nf.setBold(true);
        nameItem->setFont(nf);
        queryTable_->setItem(row, 1, nameItem);

        auto* catItem = new QTableWidgetItem(toQt(poi.category));
        catItem->setForeground(QColor(37, 99, 235));
        queryTable_->setItem(row, 2, catItem);

        put(queryTable_, row, 3, toQt(poi.region));

        auto* ratingItem = new QTableWidgetItem(QStringLiteral("★ %1").arg(poi.rating, 0, 'f', 2));
        ratingItem->setTextAlignment(Qt::AlignCenter);
        QFont rf = ratingItem->font();
        rf.setBold(true);
        ratingItem->setFont(rf);
        ratingItem->setForeground(QColor(217, 119, 6));
        queryTable_->setItem(row, 4, ratingItem);

        auto* heatItem = new QTableWidgetItem(QString::number(poi.heat, 'f', 0));
        heatItem->setTextAlignment(Qt::AlignCenter);
        heatItem->setForeground(QColor(71, 85, 105));
        queryTable_->setItem(row, 5, heatItem);

        QString cleanTags = toQt(poi.tags);
        cleanTags.replace(QLatin1Char(';'), QStringLiteral(" · "));
        auto* tagItem = new QTableWidgetItem(cleanTags);
        tagItem->setForeground(QColor(100, 116, 139));
        queryTable_->setItem(row, 6, tagItem);
    }

    if (queryTable_->rowCount() > 0) {
        queryTable_->selectRow(0);
        updateQueryDetailCard(0);
    } else if (queryDetailTitle_) {
        currentQuerySpotName_.clear();
        currentQuerySpotUid_ = -1;
        queryDetailTitle_->setText(QStringLiteral("未找到匹配的景点"));
        queryDetailInfo_->setText(QStringLiteral("尝试放宽筛选条件，或点击左上角「↺ 重置」查看全部景点"));
        if (queryDetailCatBadge_) queryDetailCatBadge_->setText(QStringLiteral("无结果"));
        if (queryDetailRegionBadge_) queryDetailRegionBadge_->setText(QStringLiteral("📍 --"));
        if (queryDetailTicketBadge_) queryDetailTicketBadge_->setText(QStringLiteral("🎫 --"));
        if (queryDetailHoursBadge_) queryDetailHoursBadge_->setText(QStringLiteral("🕒 --"));
        if (queryDetailRatingBadge_) queryDetailRatingBadge_->setText(QStringLiteral("★ --"));
        if (queryDetailHeatBadge_) queryDetailHeatBadge_->setText(QStringLiteral("🔥 --"));
        if (queryDetailMoreBtn_) queryDetailMoreBtn_->setEnabled(false);
        if (queryFavBtn_) queryFavBtn_->setText(QStringLiteral("♡ 收藏"));
    }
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
    // 地区分类的结果直接作为二次筛选条件：市优先，其次省
    filter.region = toStd(regionFilterOf(queryProvinceCombo_, queryCityCombo_));
    filter.tag = toStd(queryTagInput_->text());
    filter.minRating = queryMinRatingSpin_->value();
    filter.maxTicket = queryMaxTicketSpin_->value();
    filter.requireHours = queryRequireHoursCheck_->isChecked();

    const ts::QueryMode mode =
        static_cast<ts::QueryMode>(queryModeCombo_->currentData().toInt());
    ts::QueryStats stats;
    const bool inResult =
        (queryInResultCheck_ != nullptr && queryInResultCheck_->isChecked());
    ts::ArrayList<const ts::PoiCandidate*> hits;
    if (inResult) {
        ts::ArrayList<int> baseUids;
        baseUids.reserve(lockedQueryUids_.size());
        for (int i = 0; i < lockedQueryUids_.size(); ++i) baseUids.pushBack(lockedQueryUids_[i]);
        hits = queryEngine_.queryWithin(baseUids, keywords, &filter, queryLimitSpin_->value(), mode,
                                        &stats);
    } else {
        hits = queryEngine_.query(keywords, &filter, queryLimitSpin_->value(), mode, &stats);
    }

    queryRawUids_.clear();
    queryRawUids_.reserve(hits.size());
    for (int i = 0; i < hits.size(); ++i) {
        queryRawUids_.append(hits[i]->uid);
    }
    if (inResult) {
        lockedQueryUids_ = queryRawUids_;
        if (queryLockBadge_ != nullptr) {
            queryLockBadge_->setText(QStringLiteral("已锁定 %1 条").arg(lockedQueryUids_.size()));
        }
    }
    renderQueryTable();
    motion::fadeInView(queryTable_);

    if (queryResultBadge_ != nullptr) {
        queryResultBadge_->setText(
            QStringLiteral("展示 %1 / %2 处 · %3 μs · 扫描 %4")
                .arg(stats.returned)
                .arg(stats.candidates)
                .arg(stats.micros, 0, 'f', 1)
                .arg(stats.scanned));
    }

    const QString regionText = regionFilterOf(queryProvinceCombo_, queryCityCombo_);
    const QString scopeLabel =
        inResult ? QStringLiteral("结果内继续查询（已收敛至 %1 条）").arg(lockedQueryUids_.size())
                 : QStringLiteral("全量索引检索");
    setQueryStatus(QStringLiteral("%1 · %2 · 耗时 %3 μs\n"
                                  "候选 %4 条 → 返回 %5 条（全表扫描 %6 次）\n"
                                  "地区：%7（省 %8 · 市 %9）\n"
                                  "索引：Trie %10 节点 / 倒排 %11 词 / %12 项")
                       .arg(QString::fromUtf8(ts::queryModeName(mode)))
                       .arg(scopeLabel)
                       .arg(stats.micros, 0, 'f', 1)
                       .arg(stats.candidates)
                       .arg(stats.returned)
                       .arg(stats.scanned)
                       .arg(regionText.isEmpty() ? QStringLiteral("全部地区") : regionText)
                       .arg(queryProvinceCombo_->currentIndex() > 0
                                ? queryProvinceCombo_->currentData().toString()
                                : QStringLiteral("全部"))
                       .arg(queryCityCombo_->currentIndex() > 0
                                ? queryCityCombo_->currentData().toString()
                                : QStringLiteral("全部"))
                       .arg(queryEngine_.trieNodeCount())
                       .arg(queryEngine_.tokenCount())
                       .arg(queryEngine_.postingCount()));
}

void MemberBMainWindow::onResetQueryFilters() {
    {
        const QSignalBlocker kb(queryKeywordInput_);
        const QSignalBlocker catB(queryCategoryCombo_);
        const QSignalBlocker pb(queryProvinceCombo_);
        const QSignalBlocker cb(queryCityCombo_);
        const QSignalBlocker tb(queryTagInput_);
        const QSignalBlocker rb(queryMinRatingSpin_);
        const QSignalBlocker mb(queryMaxTicketSpin_);
        const QSignalBlocker hb(queryRequireHoursCheck_);
        const QSignalBlocker lb(queryLimitSpin_);

        queryKeywordInput_->clear();
        queryCategoryCombo_->setCurrentIndex(0);
        queryProvinceCombo_->setCurrentIndex(0);
        syncCityCombo(queryProvinceCombo_, queryCityCombo_);
        queryTagInput_->clear();
        queryMinRatingSpin_->setValue(0.0);
        queryMaxTicketSpin_->setValue(-1.0);
        queryRequireHoursCheck_->setChecked(false);
        queryLimitSpin_->setValue(30);
        if (queryInResultCheck_ != nullptr) queryInResultCheck_->setChecked(false);
        lockedQueryUids_.clear();
        if (queryLockBadge_ != nullptr) {
            queryLockBadge_->setText(QStringLiteral("未锁定"));
            queryLockBadge_->setStyleSheet(QStringLiteral(
                "QLabel { background:%1; color:%2; border-radius:8px; padding:1px 7px; "
                "font-size:10.5px; font-weight:700; }")
                                               .arg(QString::fromUtf8(bg::kSunken),
                                                    QString::fromUtf8(ink::kMuted)));
        }
        if (queryClearLockBtn_ != nullptr) queryClearLockBtn_->setVisible(false);
    }
    querySortMode_ = 0;
    for (int j = 0; j < querySortBtns_.size(); ++j) {
        querySortBtns_[j]->setChecked(j == 0);
    }
    syncQueryQuickPills();
    onQuery();
    motion::showToast(this, QStringLiteral("已重置全部筛选与排序条件"), motion::ToastTone::Info, 1800);
}

void MemberBMainWindow::updateQueryDetailCard(int row) {
    if (!queryDetailTitle_ || row < 0 || row >= queryUids_.size()) return;
    const ts::PoiCandidate* poi = catalog_.byUid(queryUids_[row]);
    if (poi == nullptr) return;
    currentQuerySpotName_ = toQt(poi->name);
    currentQuerySpotUid_ = poi->uid;

    queryDetailTitle_->setText(toQt(poi->name));
    if (queryDetailCatBadge_) {
        queryDetailCatBadge_->setText(poi->category.empty() ? QStringLiteral("景点") : toQt(poi->category));
    }
    if (queryDetailRegionBadge_) {
        queryDetailRegionBadge_->setText(QStringLiteral("📍 %1").arg(
            poi->region.empty() ? QStringLiteral("全国") : toQt(poi->region)));
    }
    const QString ticketText = poi->ticket.empty() ? QStringLiteral("详见公告") : toQt(poi->ticket);
    const QString hoursText = poi->hours.empty() ? QStringLiteral("全天 / 详见公告") : toQt(poi->hours);
    auto shortBadge = [](const QString& s, int maxLen) {
        return (s.size() > maxLen) ? (s.left(maxLen) + QStringLiteral("…")) : s;
    };
    if (queryDetailTicketBadge_) {
        queryDetailTicketBadge_->setText(QStringLiteral("🎫 %1").arg(shortBadge(ticketText, 16)));
        queryDetailTicketBadge_->setToolTip(QStringLiteral("门票信息：%1").arg(ticketText));
    }
    if (queryDetailHoursBadge_) {
        queryDetailHoursBadge_->setText(QStringLiteral("🕒 %1").arg(shortBadge(hoursText, 18)));
        queryDetailHoursBadge_->setToolTip(QStringLiteral("开放时间：%1").arg(hoursText));
    }
    if (queryDetailRatingBadge_) {
        queryDetailRatingBadge_->setText(QStringLiteral("★ %1").arg(poi->rating, 0, 'f', 2));
    }
    if (queryDetailHeatBadge_) {
        queryDetailHeatBadge_->setText(QStringLiteral("🔥 %1").arg(poi->heat, 0, 'f', 0));
    }
    if (queryDetailMoreBtn_) {
        queryDetailMoreBtn_->setEnabled(true);
    }
    if (queryFavBtn_) {
        const bool fav = (currentUserId_ > 0) && users_.isFavorite(currentUserId_, poi->uid);
        queryFavBtn_->setText(fav ? QStringLiteral("♥ 已收藏") : QStringLiteral("♡ 收藏"));
    }

    QString info;
    if (!poi->summary.empty()) {
        info = toQt(poi->summary).simplified();
        if (info.size() > 105) {
            info = info.left(105) + QStringLiteral("…（点击右侧「查看全部信息」浏览完整内容）");
        }
    } else if (!poi->tags.empty()) {
        QString tags = toQt(poi->tags);
        tags.replace(QLatin1Char(';'), QStringLiteral(" · "));
        info = QStringLiteral("特色标签：%1").arg(tags);
    } else {
        info = QStringLiteral("点击右侧「查看全部信息」浏览详细资料，或一键进入高德实景地图导航");
    }
    queryDetailInfo_->setText(info);
    motion::fadeIn(queryDetailTitle_);
}

void MemberBMainWindow::showSpotFullDetailDialog(int uid) {
    const ts::PoiCandidate* poi = (uid >= 0) ? catalog_.byUid(uid) : nullptr;
    if (poi == nullptr) return;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("景点详细信息 · %1").arg(toQt(poi->name)));
    dlg.resize(650, 580);
    dlg.setMinimumSize(520, 440);

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(16, 16, 16, 14);
    root->setSpacing(12);

    // 1. 顶部深海极光 Hero 头部
    auto* hero = new GradientPanel(GradientPanel::Surface::Hero, &dlg);
    auto* heroLay = new QHBoxLayout(hero);
    heroLay->setContentsMargins(20, 16, 20, 16);
    heroLay->setSpacing(14);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(6);
    auto* topBadges = new QHBoxLayout();
    topBadges->setSpacing(6);
    auto* catPill = new QLabel(poi->category.empty() ? QStringLiteral("景点") : toQt(poi->category), hero);
    catPill->setStyleSheet(heroGlassPillStyle(QStringLiteral("#FFFFFF"), QStringLiteral("rgba(56,189,248,0.32)")));
    auto* regPill = new QLabel(QStringLiteral("📍 %1").arg(
        poi->region.empty() ? QStringLiteral("全国") : toQt(poi->region)), hero);
    regPill->setStyleSheet(heroGlassPillStyle());
    topBadges->addWidget(catPill);
    topBadges->addWidget(regPill);
    topBadges->addStretch(1);
    titleCol->addLayout(topBadges);

    auto* nameLbl = new QLabel(toQt(poi->name), hero);
    nameLbl->setWordWrap(true);
    nameLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    nameLbl->setStyleSheet(QStringLiteral(
        "color:#FFFFFF; font-size:21px; font-weight:800; background:transparent; border:none;"));
    titleCol->addWidget(nameLbl);

    if (!poi->nameEn.empty()) {
        auto* enLbl = new QLabel(toQt(poi->nameEn), hero);
        enLbl->setWordWrap(true);
        enLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        enLbl->setStyleSheet(QStringLiteral(
            "color:#BFDBFE; font-size:12.5px; font-weight:600; background:transparent; border:none;"));
        titleCol->addWidget(enLbl);
    }
    heroLay->addLayout(titleCol, 1);

    auto* scoreCol = new QVBoxLayout();
    scoreCol->setSpacing(6);
    scoreCol->setAlignment(Qt::AlignVCenter | Qt::AlignRight);
    auto* ratLbl = new QLabel(QStringLiteral("★ %1").arg(poi->rating, 0, 'f', 2), hero);
    ratLbl->setAlignment(Qt::AlignCenter);
    ratLbl->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.18); color:#FDE047; padding:6px 14px; "
        "border-radius:10px; font-size:16px; font-weight:800; border:1px solid rgba(255,255,255,0.24);"));
    auto* heatLbl = new QLabel(QStringLiteral("🔥 热度 %1").arg(poi->heat, 0, 'f', 0), hero);
    heatLbl->setAlignment(Qt::AlignCenter);
    heatLbl->setStyleSheet(QStringLiteral(
        "background:rgba(255,255,255,0.16); color:#FFFFFF; padding:5px 12px; "
        "border-radius:10px; font-size:12.5px; font-weight:700; border:1px solid rgba(255,255,255,0.22);"));
    scoreCol->addWidget(ratLbl);
    scoreCol->addWidget(heatLbl);
    heroLay->addLayout(scoreCol);
    root->addWidget(hero);

    // 2. 中部可滚动完整信息区（绝不截断）
    auto* scroll = new QScrollArea(&dlg);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background:transparent; border:none; }"
        "QScrollArea > QWidget > QWidget { background:transparent; }"));

    auto* body = new QWidget();
    auto* bodyLay = new QVBoxLayout(body);
    bodyLay->setContentsMargins(2, 2, 6, 4);
    bodyLay->setSpacing(12);

    // 2.1 实用信息卡片
    auto* metaCard = new QFrame(body);
    metaCard->setObjectName(QStringLiteral("FullSpotMetaCard"));
    metaCard->setStyleSheet(surfaceCardStyle(QStringLiteral("FullSpotMetaCard"), 14));
    auto* metaGrid = new QGridLayout(metaCard);
    metaGrid->setContentsMargins(16, 14, 16, 14);
    metaGrid->setHorizontalSpacing(14);
    metaGrid->setVerticalSpacing(10);
    metaGrid->setColumnStretch(1, 1);

    int gridRow = 0;
    auto addField = [&](const QString& label, const QString& value, bool isLink = false) {
        auto* kLbl = new QLabel(label, metaCard);
        kLbl->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        kLbl->setMinimumWidth(84);
        kLbl->setStyleSheet(QStringLiteral(
            "color:%1; font-size:12.5px; font-weight:700; background:transparent; border:none;")
                                .arg(QString::fromUtf8(ink::kMuted)));
        auto* vLbl = new QLabel(metaCard);
        vLbl->setWordWrap(true);
        vLbl->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                      (isLink ? Qt::LinksAccessibleByMouse : Qt::NoTextInteraction));
        if (isLink) {
            vLbl->setOpenExternalLinks(true);
            const QString escaped = value.toHtmlEscaped();
            vLbl->setText(QStringLiteral("<a href=\"%1\" style=\"color:#2563EB; text-decoration:none;\">%1</a>")
                              .arg(escaped));
        } else {
            vLbl->setText(value);
        }
        vLbl->setStyleSheet(QStringLiteral(
            "color:%1; font-size:13px; line-height:1.5; background:transparent; border:none;")
                                .arg(QString::fromUtf8(ink::kTitle)));
        metaGrid->addWidget(kLbl, gridRow, 0);
        metaGrid->addWidget(vLbl, gridRow, 1);
        ++gridRow;
    };

    addField(QStringLiteral("📍 归属地区"),
             poi->region.empty() ? QStringLiteral("全国 / 暂未细分") : toQt(poi->region));
    addField(QStringLiteral("🏷️ 景点类别"),
             poi->category.empty() ? QStringLiteral("景点") : toQt(poi->category));
    addField(QStringLiteral("🎫 门票信息"),
             poi->ticket.empty() ? QStringLiteral("暂未收录（以景区当日公告为准）") : toQt(poi->ticket));
    addField(QStringLiteral("🕒 开放时间"),
             poi->hours.empty() ? QStringLiteral("全天开放 / 详见景区官方公告") : toQt(poi->hours));
    if (poi->latitude > 15.0 && poi->longitude > 70.0) {
        addField(QStringLiteral("🧭 地理坐标"),
                 QStringLiteral("北纬 %1°  东经 %2°（WGS-84）")
                     .arg(poi->latitude, 0, 'f', 6)
                     .arg(poi->longitude, 0, 'f', 6));
    }
    if (!poi->website.empty()) {
        addField(QStringLiteral("🌐 官方网站"), toQt(poi->website), true);
    }
    const QString idInfo = poi->qid.empty()
                               ? QStringLiteral("目录编号 #%1").arg(poi->uid)
                               : QStringLiteral("目录编号 #%1  ·  Wikidata %2")
                                     .arg(poi->uid)
                                     .arg(toQt(poi->qid));
    addField(QStringLiteral("🆔 数据标识"), idInfo);
    bodyLay->addWidget(metaCard);

    // 2.2 特色标签卡片
    if (!poi->tags.empty()) {
        auto* tagCard = new QFrame(body);
        tagCard->setObjectName(QStringLiteral("FullSpotTagCard"));
        tagCard->setStyleSheet(surfaceCardStyle(QStringLiteral("FullSpotTagCard"), 14));
        auto* tagLay = new QVBoxLayout(tagCard);
        tagLay->setContentsMargins(16, 12, 16, 14);
        tagLay->setSpacing(8);
        auto* tagHead = new QLabel(QStringLiteral("✨ 全部特色标签"), tagCard);
        tagHead->setStyleSheet(QStringLiteral(
            "color:%1; font-size:13.5px; font-weight:800; background:transparent; border:none;")
                                   .arg(QString::fromUtf8(ink::kTitle)));
        tagLay->addWidget(tagHead);

        QStringList tagList = toQt(poi->tags).split(QLatin1Char(';'), Qt::SkipEmptyParts);
        QString htmlTags;
        for (const QString& rawTag : tagList) {
            const QString t = rawTag.trimmed();
            if (t.isEmpty()) continue;
            htmlTags += QStringLiteral(
                "<span style=\"display:inline-block; background:#EFF6FF; color:#1D4ED8; "
                "padding:3px 9px; margin:2px; border-radius:8px; font-size:12px; font-weight:600;\">"
                "# %1</span>&nbsp;&nbsp;").arg(t.toHtmlEscaped());
        }
        auto* tagsLbl = new QLabel(htmlTags, tagCard);
        tagsLbl->setWordWrap(true);
        tagsLbl->setTextFormat(Qt::RichText);
        tagsLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        tagsLbl->setStyleSheet(QStringLiteral("background:transparent; border:none; line-height:1.8;"));
        tagLay->addWidget(tagsLbl);
        bodyLay->addWidget(tagCard);
    }

    // 2.3 完整景点简介卡片
    auto* sumCard = new QFrame(body);
    sumCard->setObjectName(QStringLiteral("FullSpotSummaryCard"));
    sumCard->setStyleSheet(surfaceCardStyle(QStringLiteral("FullSpotSummaryCard"), 14));
    auto* sumLay = new QVBoxLayout(sumCard);
    sumLay->setContentsMargins(16, 12, 16, 16);
    sumLay->setSpacing(8);
    auto* sumHead = new QLabel(QStringLiteral("📖 景点完整简介"), sumCard);
    sumHead->setStyleSheet(QStringLiteral(
        "color:%1; font-size:13.5px; font-weight:800; background:transparent; border:none;")
                               .arg(QString::fromUtf8(ink::kTitle)));
    auto* sumBody = new QLabel(
        poi->summary.empty()
            ? QStringLiteral("该景点暂无文字简介，可点击下方按钮进入高德实景地图查看周边道路与景区设施。")
            : toQt(poi->summary),
        sumCard);
    sumBody->setWordWrap(true);
    sumBody->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sumBody->setStyleSheet(QStringLiteral(
        "color:%1; font-size:13px; line-height:1.7; background:transparent; border:none;")
                               .arg(QString::fromUtf8(ink::kBody)));
    sumLay->addWidget(sumHead);
    sumLay->addWidget(sumBody);
    bodyLay->addWidget(sumCard);
    bodyLay->addStretch(1);

    scroll->setWidget(body);
    root->addWidget(scroll, 1);

    // 3. 底部快捷操作栏
    auto* footRow = new QHBoxLayout();
    footRow->setSpacing(10);

    auto* dlgFavBtn = new QPushButton(&dlg);
    dlgFavBtn->setProperty("role", QStringLiteral("secondary"));
    dlgFavBtn->setCursor(Qt::PointingHandCursor);
    dlgFavBtn->setMinimumHeight(36);
    auto refreshDlgFav = [this, dlgFavBtn, uid]() {
        const bool fav = (currentUserId_ > 0) && users_.isFavorite(currentUserId_, uid);
        dlgFavBtn->setText(fav ? QStringLiteral("♥ 已收藏") : QStringLiteral("♡ 收藏景点"));
    };
    refreshDlgFav();

    auto* dlgNavBtn = new QPushButton(QStringLiteral("去地图导航 →"), &dlg);
    dlgNavBtn->setCursor(Qt::PointingHandCursor);
    dlgNavBtn->setMinimumHeight(36);

    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), &dlg);
    closeBtn->setProperty("role", QStringLiteral("secondary"));
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setMinimumHeight(36);

    footRow->addWidget(dlgFavBtn);
    footRow->addStretch(1);
    footRow->addWidget(dlgNavBtn);
    footRow->addWidget(closeBtn);
    root->addLayout(footRow);

    const QString spotName = toQt(poi->name);
    const QString spotRegion = toQt(poi->region);
    const double lat = poi->latitude;
    const double lon = poi->longitude;
    const bool isCampus = toQt(poi->category).contains(QStringLiteral("大学")) ||
                          spotName.contains(QStringLiteral("大学"));

    connect(dlgFavBtn, &QPushButton::clicked, &dlg, [this, uid, spotName, refreshDlgFav]() {
        if (currentUserId_ <= 0) {
            motion::showToast(this, QStringLiteral("请先登录账号后再收藏景点"),
                              motion::ToastTone::Info, 2200);
            return;
        }
        const bool willFav = !users_.isFavorite(currentUserId_, uid);
        if (session_ != nullptr) {
            QString favErr;
            if (!session_->toggleFavorite(uid, &favErr) && !favErr.isEmpty()) {
                motion::showToast(this, favErr, motion::ToastTone::Warning, 2400);
                return;
            }
        } else {
            if (willFav) users_.addFavorite(currentUserId_, uid);
            else users_.removeFavorite(currentUserId_, uid);
            syncFavoriteToServer(currentUserId_, uid, willFav);
        }
        refreshDlgFav();
        refreshUserTable();
        motion::showToast(this,
                          willFav ? QStringLiteral("♥ 已收藏景点：%1").arg(spotName)
                                  : QStringLiteral("已取消收藏：%1").arg(spotName),
                          willFav ? motion::ToastTone::Success : motion::ToastTone::Info, 1800);
    });
    connect(dlgNavBtn, &QPushButton::clicked, &dlg, [&dlg, this, spotName, spotRegion, lat, lon, isCampus]() {
        dlg.accept();
        emit navigateToSiteRequested(spotName, spotRegion, lat, lon, isCampus);
    });
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    dlg.exec();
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
    updateQueryDetailCard(row);
    if (row < 0 || row >= queryUids_.size()) return;
    if (currentUserId_ <= 0) return;
    if (session_ != nullptr) {
        session_->recordVisit(queryUids_[row], nullptr);
    } else {
        users_.recordVisit(currentUserId_, queryUids_[row]);
        syncVisitToServer(currentUserId_, queryUids_[row]);
    }
    refreshUserTable();
}

void MemberBMainWindow::setQueryStatus(const QString& text) {
    if (queryStatsLabel_ != nullptr) queryStatsLabel_->setText(text);
}

// ---------------------------------------------------------------------------
// 悬浮 3 秒景点图片预览控制器（支持检索结果、Trie 前缀联想与推荐榜单）
// ---------------------------------------------------------------------------
void MemberBMainWindow::setupSpotHoverPreview() {
    hoverPreviewTimer_ = new QTimer(this);
    hoverPreviewTimer_->setSingleShot(true);
    hoverPreviewTimer_->setInterval(3000);
    connect(hoverPreviewTimer_, &QTimer::timeout, this,
            &MemberBMainWindow::triggerSpotHoverPreview);

    auto attachView = [this](QAbstractItemView* view) {
        if (view == nullptr || view->viewport() == nullptr) return;
        view->setMouseTracking(true);
        view->viewport()->setMouseTracking(true);
        view->viewport()->installEventFilter(this);
        if (QScrollBar* sb = view->verticalScrollBar()) {
            connect(sb, &QScrollBar::valueChanged, this,
                    [this](int) { cancelSpotHoverPreview(); });
        }
    };
    attachView(queryTable_);
    attachView(autocompleteList_);
    attachView(recommendTable_);

    if (tabs_ != nullptr) {
        connect(tabs_, &QTabWidget::currentChanged, this,
                [this](int) { cancelSpotHoverPreview(); });
    }
}

void MemberBMainWindow::cancelSpotHoverPreview() {
    if (hoverPreviewTimer_ != nullptr) hoverPreviewTimer_->stop();
    hoverTargetView_ = nullptr;
    hoverTargetRow_ = -1;
    if (spotPreviewCard_ != nullptr) {
        spotPreviewCard_->hideSmooth();
    }
}

bool MemberBMainWindow::eventFilter(QObject* obj, QEvent* event) {
    QWidget* vp = qobject_cast<QWidget*>(obj);
    const bool isTrackedViewport =
        (vp != nullptr) &&
        ((queryTable_ != nullptr && vp == queryTable_->viewport()) ||
         (autocompleteList_ != nullptr && vp == autocompleteList_->viewport()) ||
         (recommendTable_ != nullptr && vp == recommendTable_->viewport()));

    if (isTrackedViewport) {
        switch (event->type()) {
            case QEvent::MouseMove: {
                auto* me = static_cast<QMouseEvent*>(event);
                const QPoint pos = me->position().toPoint();
                const QPoint globalPos = me->globalPosition().toPoint();
                int row = -1;
                QRect itemRectLocal;
                QWidget* ownerView = nullptr;

                if (queryTable_ != nullptr && vp == queryTable_->viewport()) {
                    ownerView = queryTable_;
                    const QModelIndex idx = queryTable_->indexAt(pos);
                    if (idx.isValid()) {
                        row = idx.row();
                        itemRectLocal = queryTable_->visualRect(idx);
                    }
                } else if (autocompleteList_ != nullptr && vp == autocompleteList_->viewport()) {
                    ownerView = autocompleteList_;
                    const QModelIndex idx = autocompleteList_->indexAt(pos);
                    if (idx.isValid()) {
                        row = idx.row();
                        itemRectLocal = autocompleteList_->visualRect(idx);
                    }
                } else if (recommendTable_ != nullptr && vp == recommendTable_->viewport()) {
                    ownerView = recommendTable_;
                    const QModelIndex idx = recommendTable_->indexAt(pos);
                    if (idx.isValid()) {
                        row = idx.row();
                        itemRectLocal = recommendTable_->visualRect(idx);
                    }
                }

                if (row < 0) {
                    cancelSpotHoverPreview();
                } else if (ownerView == hoverTargetView_ && row == hoverTargetRow_) {
                    hoverCursorGlobalPos_ = globalPos;
                } else {
                    if (hoverPreviewTimer_ != nullptr) hoverPreviewTimer_->stop();
                    if (spotPreviewCard_ != nullptr) spotPreviewCard_->hideSmooth();
                    hoverTargetView_ = ownerView;
                    hoverTargetRow_ = row;
                    hoverCursorGlobalPos_ = globalPos;
                    hoverRowRectGlobal_ =
                        QRect(vp->mapToGlobal(itemRectLocal.topLeft()), itemRectLocal.size());
                    if (hoverPreviewTimer_ != nullptr) hoverPreviewTimer_->start();
                }
                break;
            }
            case QEvent::Leave:
            case QEvent::Wheel:
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonDblClick:
            case QEvent::Hide:
                cancelSpotHoverPreview();
                break;
            default:
                break;
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

void MemberBMainWindow::triggerSpotHoverPreview() {
    if (hoverTargetView_ == nullptr || hoverTargetRow_ < 0 || !isVisible()) return;

    const ts::PoiCandidate* poi = nullptr;
    QString fallbackName;

    if (hoverTargetView_ == queryTable_) {
        if (hoverTargetRow_ < queryUids_.size()) {
            poi = catalog_.byUid(queryUids_[hoverTargetRow_]);
        }
    } else if (hoverTargetView_ == recommendTable_) {
        if (hoverTargetRow_ < recommendUids_.size()) {
            poi = catalog_.byUid(recommendUids_[hoverTargetRow_]);
        }
    } else if (hoverTargetView_ == autocompleteList_) {
        if (QListWidgetItem* item = autocompleteList_->item(hoverTargetRow_)) {
            fallbackName = item->text().trimmed();
            if (catalogReady_ && !fallbackName.isEmpty()) {
                const auto& all = catalog_.items();
                for (int i = 0; i < all.size(); ++i) {
                    if (toQt(all[i].name) == fallbackName) {
                        poi = &all[i];
                        break;
                    }
                }
            }
        }
    }

    SpotPreviewData data;
    if (poi != nullptr) {
        data.uid = poi->uid;
        data.name = toQt(poi->name);
        data.category = toQt(poi->category);
        data.region = toQt(poi->region);
        data.ticket = toQt(poi->ticket);
        data.rating = poi->rating;
        data.heat = poi->heat;
    } else if (!fallbackName.isEmpty()) {
        data.name = fallbackName;
    } else {
        return;
    }

    QWidget* hostWin = window() != nullptr ? window() : this;
    if (spotPreviewCard_ == nullptr) {
        spotPreviewCard_ = new SpotPreviewCard(hostWin);
    } else if (spotPreviewCard_->parentWidget() != hostWin) {
        spotPreviewCard_->setParent(hostWin);
    }

    const QString baseUrl =
        (session_ != nullptr && session_->remoteStore() != nullptr)
            ? session_->remoteStore()->config().baseUrl
            : remote_.config().baseUrl;
    spotPreviewCard_->setServerBaseUrl(baseUrl);
    spotPreviewCard_->showForSpot(data, hoverCursorGlobalPos_, hoverRowRectGlobal_);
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

    // 园区切换先按地区（城市）收窄：220 个内置园区平铺在一格里很难找
    nearbyRegionCombo_ = new QComboBox();
    nearbyRegionCombo_->addItem(QStringLiteral("全部地区"), QString());
    nearbyRegionCombo_->setItemData(0, QStringLiteral("全部 %1 个园区").arg(ts::Dataset::siteCount()),
                                    Qt::ToolTipRole);
    {
        QMap<QString, int> siteRegions;
        for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
            siteRegions[toQt(ts::Dataset::siteInfo(i).region)] += 1;
        }
        for (auto it = siteRegions.constBegin(); it != siteRegions.constEnd(); ++it) {
            nearbyRegionCombo_->addItem(it.key(), it.key());
            nearbyRegionCombo_->setItemData(nearbyRegionCombo_->count() - 1,
                                            QStringLiteral("%1 · %2 个园区").arg(it.key()).arg(it.value()),
                                            Qt::ToolTipRole);
        }
    }
    form->addRow(QStringLiteral("地区"), nearbyRegionCombo_);

    siteCombo_ = new QComboBox();
    form->addRow(QStringLiteral("园区"), siteCombo_);
    rebuildNearbySiteCombo(-1);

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

    // 高德「搜周边」快捷分类胶囊
    auto* quickFacLbl = new QLabel(QStringLiteral("一键找周边："));
    quickFacLbl->setStyleSheet(QStringLiteral("color:#334155; font-weight:700; margin-top:4px;"));
    form->addRow(quickFacLbl);

    auto* fRow1 = new QHBoxLayout();
    auto* fRow2 = new QHBoxLayout();
    auto addFacPill = [&](QHBoxLayout* row, const QString& label, const QString& cat) {
        auto* btn = new QPushButton(label);
        btn->setProperty("role", QStringLiteral("secondary"));
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, cat]() {
            nearbyCategoryCombo_->setCurrentText(cat);
            onNearbyQuery();
        });
        row->addWidget(btn);
    };
    addFacPill(fRow1, QStringLiteral("全部"), QStringLiteral(""));
    addFacPill(fRow1, QStringLiteral("洗手间"), QStringLiteral("洗手间"));
    addFacPill(fRow1, QStringLiteral("饭店"), QStringLiteral("饭店"));
    addFacPill(fRow1, QStringLiteral("超市"), QStringLiteral("超市"));
    addFacPill(fRow2, QStringLiteral("咖啡馆"), QStringLiteral("咖啡馆"));
    addFacPill(fRow2, QStringLiteral("图书馆"), QStringLiteral("图书馆"));
    addFacPill(fRow2, QStringLiteral("停车场"), QStringLiteral("停车场"));
    addFacPill(fRow2, QStringLiteral("医务室"), QStringLiteral("医务室"));
    form->addRow(fRow1);
    form->addRow(fRow2);

    nearbyStatsLabel_ = new QLabel(QStringLiteral("等待查询"));
    nearbyStatsLabel_->setWordWrap(true);
    nearbyStatsLabel_->setStyleSheet(QStringLiteral(
        "background:#f8fafc; border:1px solid #e2e8f0; border-radius:8px; padding:6px;"
        "color:#334155; font-size:11px;"));
    form->addRow(nearbyStatsLabel_);

    layout->addWidget(left);

    auto* rightPanel = new QWidget();
    auto* rightVBox = new QVBoxLayout(rightPanel);
    rightVBox->setContentsMargins(0, 0, 0, 0);
    rightVBox->setSpacing(10);

    // 顶部「最近设施速览卡」
    auto* nearCard = new QFrame(rightPanel);
    nearCard->setObjectName(QStringLiteral("NearestCard"));
    nearCard->setStyleSheet(QStringLiteral(
        "QFrame#NearestCard { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #065f46, stop:1 #059669);"
        "border-radius:12px; border:none; }"));
    auto* ncLayout = new QVBoxLayout(nearCard);
    ncLayout->setContentsMargins(18, 12, 18, 12);
    ncLayout->setSpacing(4);
    nearestCardTitle_ = new QLabel(QStringLiteral("最近推荐设施"), nearCard);
    nearestCardTitle_->setStyleSheet(QStringLiteral("color:#ffffff; font-size:17px; font-weight:800; border:none; background:transparent;"));
    nearestCardMeta_ = new QLabel(QStringLiteral("按真实路网距离升序排序（非直线距离）"), nearCard);
    nearestCardMeta_->setStyleSheet(QStringLiteral("color:#d1fae5; font-size:12px; border:none; background:transparent;"));
    ncLayout->addWidget(nearestCardTitle_);
    ncLayout->addWidget(nearestCardMeta_);
    rightVBox->addWidget(nearCard);

    // 路网小地图：半径圈 + 真实街道 + 设施点位，用来解释「距离与方位」
    auto* mapBox = new QGroupBox(QStringLiteral("周边分布实景图（高德卫星影像 · 半径圈）"));
    auto* mapBoxLayout = new QVBoxLayout(mapBox);
    mapBoxLayout->setContentsMargins(8, 8, 8, 8);
    nearbyMap_ = new NearbyMapWidget(mapBox);
    nearbyMap_->setMinimumHeight(252);
    mapBoxLayout->addWidget(nearbyMap_);
    rightVBox->addWidget(mapBox, 0);

    auto* right = new QGroupBox(QStringLiteral("周边设施（按真实路网距离升序，实时联动刷新）"));
    auto* rightLayout = new QVBoxLayout(right);
    nearbyTable_ = new QTableWidget(0, 7);
    setReadOnlyTable(nearbyTable_,
                     {QStringLiteral("排名"), QStringLiteral("名称"), QStringLiteral("类别"),
                      QStringLiteral("路网距离(m)"), QStringLiteral("预计耗时"),
                      QStringLiteral("直线(m)"), QStringLiteral("评分")});
    rightLayout->addWidget(nearbyTable_);
    rightVBox->addWidget(right, 1);
    layout->addWidget(rightPanel, 1);

    connect(nearbyRegionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) {
                // 换地区时尽量保留当前园区；它不在新地区里就落到该地区第一个
                rebuildNearbySiteCombo(route_.siteIndex());
                onSiteChanged(siteCombo_->currentIndex());
            });
    connect(siteCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MemberBMainWindow::onSiteChanged);
    connect(nearbyPoiCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onNearbyQuery(); });
    connect(nearbyRadiusSpin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this](double) { onNearbyQuery(); });
    connect(nearbyModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onNearbyQuery(); });
    connect(nearbyLimitSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { onNearbyQuery(); });
    connect(queryBtn, &QPushButton::clicked, this, &MemberBMainWindow::onNearbyQuery);
    connect(nearbyTable_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (nearbyMap_ != nullptr) nearbyMap_->setHighlightIndex(row);
    });
    connect(nearbyMap_, &NearbyMapWidget::pointActivated, this, [this](int index) {
        if (nearbyTable_ == nullptr || index < 0 || index >= nearbyTable_->rowCount()) return;
        nearbyTable_->selectRow(index);
        if (QTableWidgetItem* item = nearbyTable_->item(index, 0)) {
            nearbyTable_->scrollToItem(item, QAbstractItemView::PositionAtCenter);
        }
    });

    return page;
}

void MemberBMainWindow::rebuildNearbySiteCombo(int keepSiteIndex) {
    if (siteCombo_ == nullptr) return;
    const QString region = nearbyRegionCombo_ != nullptr
                               ? nearbyRegionCombo_->currentData().toString()
                               : QString();
    const QSignalBlocker blocker(siteCombo_);
    siteCombo_->clear();
    int seq = 0;
    int restore = -1;
    for (int i = 0; i < ts::Dataset::siteCount(); ++i) {
        const ts::SiteInfo info = ts::Dataset::siteInfo(i);
        const QString siteRegion = toQt(info.region);
        if (!region.isEmpty() && siteRegion != region) continue;
        ++seq;
        siteCombo_->addItem(QStringLiteral("%1. %2 · %3")
                                .arg(seq, 2, 10, QLatin1Char('0'))
                                .arg(toQt(info.name), siteRegion),
                            i);
        if (i == keepSiteIndex) restore = siteCombo_->count() - 1;
    }
    siteCombo_->setCurrentIndex(restore >= 0 ? restore : 0);
    siteCombo_->setEnabled(siteCombo_->count() > 0);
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
    onNearbyQuery();
}

void MemberBMainWindow::onNearbyQuery() {
    if (nearbyTable_ == nullptr) return;
    nearbyTable_->setRowCount(0);
    nearbyNodeIds_.clear();

    const ts::ArrayList<ts::PoiInfo>& pois = route_.pois();
    const int poiIndex = nearbyPoiCombo_->currentIndex();
    if (poiIndex < 0 || poiIndex >= pois.size()) {
        setNearbyStatus(QStringLiteral("没有可用的起点 POI"));
        if (nearbyMap_ != nullptr) nearbyMap_->clearAll();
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

    // 小地图：底图 + 命中设施（顺序与表格行一致，便于双向联动）
    if (nearbyMap_ != nullptr) {
        // 底图铺到当前站点真实位置（WGS-84 -> GCJ-02 由控件内部完成）
        const SiteGeo geo = siteGeoFor(route_.site());
        nearbyMap_->setGeoAnchor(geo.lat, geo.lon);
        nearbyMap_->setScene(&route_.graph(), pois[poiIndex].nodeId, toQt(pois[poiIndex].name),
                             query.radiusMeters);
        QVector<NearbyMapWidget::Point> mapPoints;
        for (int i = 0; i < items.size(); ++i) {
            NearbyMapWidget::Point pt;
            pt.nodeId = items[i].nodeId;
            pt.name = toQt(items[i].name);
            pt.category = toQt(items[i].category);
            pt.roadDistance = items[i].roadDistance;
            mapPoints.append(pt);
        }
        nearbyMap_->setPoints(mapPoints);
    }

    const double estSpeedMps = (query.modeMask & ts::kModeShuttle) ? 4.5
                               : ((query.modeMask & ts::kModeBike) ? 3.2 : 1.3);
    const QString modePrefix = (query.modeMask & ts::kModeShuttle) ? QStringLiteral("电瓶车/步行约 ")
                               : ((query.modeMask & ts::kModeBike) ? QStringLiteral("骑行约 ")
                                                                   : QStringLiteral("步行约 "));

    for (int i = 0; i < items.size(); ++i) {
        const ts::NearbyItem& item = items[i];
        const int row = nearbyTable_->rowCount();
        nearbyTable_->insertRow(row);
        const int mins = std::max(1, static_cast<int>(std::round(item.roadDistance / estSpeedMps / 60.0)));
        put(nearbyTable_, row, 0, QString::number(item.rank));
        put(nearbyTable_, row, 1, toQt(item.name));
        put(nearbyTable_, row, 2, toQt(item.category));
        put(nearbyTable_, row, 3, QString::number(item.roadDistance, 'f', 1));
        put(nearbyTable_, row, 4, modePrefix + QStringLiteral("%1 分钟").arg(mins));
        put(nearbyTable_, row, 5, QString::number(item.straightDistance, 'f', 1));
        put(nearbyTable_, row, 6, QString::number(item.rating, 'f', 2));
        nearbyNodeIds_.append(item.nodeId);
    }

    updateNearestNearbyCard();
    setNearbyStatus(QStringLiteral("半径内可达 %1 个节点，类别命中 %2 个，Dijkstra 出堆 %3 次，"
                                   "耗时 %4 μs，返回 %5 条")
                        .arg(stats.considered)
                        .arg(stats.matched)
                        .arg(stats.settled)
                        .arg(stats.micros, 0, 'f', 1)
                        .arg(items.size()));
}

void MemberBMainWindow::updateNearestNearbyCard() {
    if (!nearestCardTitle_) return;
    if (nearbyTable_->rowCount() == 0) {
        nearestCardTitle_->setText(QStringLiteral("当前半径内暂无该类别设施"));
        nearestCardMeta_->setText(QStringLiteral("可尝试调大搜索半径，或点击上方「全部」查看周边所有设施"));
        return;
    }
    int bestRow = 0;
    for (int r = 0; r < nearbyTable_->rowCount(); ++r) {
        if (nearbyTable_->item(r, 3)->text().toDouble() > 0.1) {
            bestRow = r;
            break;
        }
    }
    const QString name = nearbyTable_->item(bestRow, 1)->text();
    const QString cat = nearbyTable_->item(bestRow, 2)->text();
    const QString dist = nearbyTable_->item(bestRow, 3)->text();
    const QString eta = nearbyTable_->item(bestRow, 4)->text();
    const QString rating = nearbyTable_->item(bestRow, 6)->text();
    nearestCardTitle_->setText(QStringLiteral("距离最近：%1（%2）").arg(name, cat));
    nearestCardMeta_->setText(QStringLiteral("真实路网距离 %1 米  ·  %2  ·  评分 ★%3  ·  共找到 %4 处设施")
                                  .arg(dist, eta, rating)
                                  .arg(nearbyTable_->rowCount()));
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

    auto makeErrorLabel = []() {
        auto* label = new QLabel();
        label->setWordWrap(true);
        label->setStyleSheet(QStringLiteral("color:#b91c1c; font-size:12px;"));
        label->hide();
        return label;
    };

    // ------------------------------------------------------------------
    // 左：账号总览（只读）+ 我的画像
    // ------------------------------------------------------------------
    auto* left = new QGroupBox(QStringLiteral("账号总览（点击一行仅查看详情，切换身份需口令）"));
    auto* leftLayout = new QVBoxLayout(left);

    userTable_ = new QTableWidget(0, 5);
    setReadOnlyTable(userTable_,
                     {QStringLiteral("uid"), QStringLiteral("用户名"), QStringLiteral("角色"),
                      QStringLiteral("兴趣标签"), QStringLiteral("收藏 / 足迹")});
    leftLayout->addWidget(userTable_, 1);

    auto* saveRow = new QHBoxLayout();
    auto* saveBtn = new QPushButton(remoteReady_
                                        ? QStringLiteral("同步到服务器（并写本地快照）")
                                        : QStringLiteral("立即保存到 users.csv"));
    saveBtn->setProperty("role", QStringLiteral("secondary"));
    auto* autoSaveHint = new QLabel(QStringLiteral("· 变更已自动落盘"));
    autoSaveHint->setStyleSheet(QStringLiteral("color:#047857; font-size:11px;"));
    saveRow->addWidget(saveBtn);
    saveRow->addWidget(autoSaveHint);
    saveRow->addStretch(1);
    leftLayout->addLayout(saveRow);

    userStatusLabel_ = new QLabel(QStringLiteral("未登录"));
    userStatusLabel_->setWordWrap(true);
    userStatusLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:11px;"));
    leftLayout->addWidget(userStatusLabel_);

    auto* profileBox = new QGroupBox(QStringLiteral("我的兴趣画像 / 收藏 / 足迹"));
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
    interestCol->addWidget(new QLabel(QStringLiteral("兴趣标签（双击删除）")));
    interestList_ = new QListWidget();
    interestCol->addWidget(interestList_);
    lists->addLayout(interestCol);

    auto* favCol = new QVBoxLayout();
    favCol->addWidget(new QLabel(QStringLiteral("收藏景点（双击查看）")));
    favoriteList_ = new QListWidget();
    favCol->addWidget(favoriteList_);
    lists->addLayout(favCol);

    auto* histCol = new QVBoxLayout();
    histCol->addWidget(new QLabel(QStringLiteral("浏览历史（双击查看）")));
    historyList_ = new QListWidget();
    histCol->addWidget(historyList_);
    lists->addLayout(histCol);

    profileLayout->addLayout(lists, 1);
    leftLayout->addWidget(profileBox, 0);

    layout->addWidget(left, 3);

    // ------------------------------------------------------------------
    // 右：账号摘要 + 去登录
    // 登录 / 注册表单已抽成独立界面 src/ui/auth_page.{h,cpp}：
    // 启动时未登录先进登录页，这里的按钮只是「回去」的入口。
    // ------------------------------------------------------------------
    auto* right = new QGroupBox(QStringLiteral("账号与身份"));
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setSpacing(10);

    auto* summary = new QFrame(right);
    summary->setObjectName(QStringLiteral("AccountSummaryCard"));
    summary->setStyleSheet(QStringLiteral(
        "QFrame#AccountSummaryCard { background:#ffffff; border:1px solid #e2e8f0;"
        "border-radius:12px; }"
        "QFrame#AccountSummaryCard QLabel { border:none; background:transparent; }"));
    auto* summaryLayout = new QVBoxLayout(summary);
    summaryLayout->setContentsMargins(16, 16, 16, 16);
    summaryLayout->setSpacing(6);

    accountAvatarLabel_ = new QLabel(summary);
    accountAvatarLabel_->setFixedSize(64, 64);
    accountAvatarLabel_->setPixmap(makeUserAvatarPixmap(QString(), 64, 0));
    summaryLayout->addWidget(accountAvatarLabel_, 0, Qt::AlignHCenter);
    summaryLayout->addSpacing(4);

    accountNameLabel_ = new QLabel(QStringLiteral("游客（未登录）"), summary);
    accountNameLabel_->setAlignment(Qt::AlignCenter);
    accountNameLabel_->setStyleSheet(
        QStringLiteral("color:#0f172a; font-size:16px; font-weight:800;"));
    summaryLayout->addWidget(accountNameLabel_);

    accountRoleLabel_ = new QLabel(summary);
    accountRoleLabel_->setAlignment(Qt::AlignCenter);
    accountRoleLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:12px;"));
    summaryLayout->addWidget(accountRoleLabel_);

    accountSummaryLabel_ = new QLabel(summary);
    accountSummaryLabel_->setAlignment(Qt::AlignCenter);
    accountSummaryLabel_->setWordWrap(true);
    accountSummaryLabel_->setStyleSheet(QStringLiteral("color:#64748b; font-size:11.5px;"));
    summaryLayout->addWidget(accountSummaryLabel_);

    rightLayout->addWidget(summary);

    authButton_ = new QPushButton(QStringLiteral("去登录 / 注册账号"), right);
    authButton_->setMinimumHeight(38);
    authButton_->setCursor(Qt::PointingHandCursor);
    authButton_->setToolTip(QStringLiteral("打开独立的登录 / 注册界面"));
    rightLayout->addWidget(authButton_);

    logoutButton_ = new QPushButton(QStringLiteral("退出登录"), right);
    logoutButton_->setProperty("role", QStringLiteral("secondary"));
    logoutButton_->setMinimumHeight(32);
    logoutButton_->setCursor(Qt::PointingHandCursor);
    rightLayout->addWidget(logoutButton_);

    // ---- 安全说明 ----
    const QString tipsText =
        remoteReady_
            ? QStringLiteral("\u25cf 账号由服务器托管：口令在服务端校验（PBKDF2），本地只保留画像快照。\n"
                             "\u25cf 账号表点击只查看详情；切换身份必须输入目标账号口令。\n"
                             "\u25cf 断网时自动回退本地 CSV，恢复后重新同步服务器账号表。")
            : QStringLiteral("\u25cf 口令以「每用户独立盐 + 1024 轮 FNV-1a」保存摘要，CSV 中没有明文。\n"
                             "\u25cf 连续 5 次口令错误会锁定该用户名 30 秒。\n"
                             "\u25cf 账号表点击只查看详情；切换身份必须输入目标账号口令。");
    auto* tips = new QLabel(tipsText, right);
    tips->setWordWrap(true);
    tips->setStyleSheet(QStringLiteral(
        "color:#475569; font-size:11.5px; background:#f8fafc; border:1px solid #e2e8f0;"
        "border-radius:7px; padding:8px;"));
    rightLayout->addWidget(tips);
    rightLayout->addStretch(1);

    layout->addWidget(right, 2);

    // ------------------------------------------------------------------
    // 信号连接
    // ------------------------------------------------------------------
    connect(authButton_, &QPushButton::clicked, this, &MemberBMainWindow::onAuthRequested);
    connect(logoutButton_, &QPushButton::clicked, this, &MemberBMainWindow::onLogout);

    auto addInterestTag = [this]() {
        if (currentUserId_ <= 0) {
            userStatusLabel_->setText(QStringLiteral("请先登录后再维护兴趣画像"));
            return;
        }
        const QString tag = interestTagInput_->text().trimmed();
        if (tag.isEmpty()) return;
        users_.addInterest(currentUserId_, tag.toStdString());
        interestTagInput_->clear();
        onSaveInterests();
    };
    connect(addTagBtn, &QPushButton::clicked, this, addInterestTag);
    connect(interestTagInput_, &QLineEdit::returnPressed, this, addInterestTag);

    // 双击删除兴趣标签并立即同步到推荐页
    connect(interestList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (!item || currentUserId_ <= 0) return;
        const QString removed = item->text();
        delete interestList_->takeItem(interestList_->row(item));
        onSaveInterests();
        userStatusLabel_->setText(QStringLiteral("已移除兴趣标签「%1」并同步推荐页").arg(removed));
    });

    // 双击收藏或浏览历史中的景点，直接跳到查询页展示完整信息
    auto jumpToSpot = [this](QListWidgetItem* item) {
        if (!item) return;
        focusSpotByName(item->text());
    };
    connect(favoriteList_, &QListWidget::itemDoubleClicked, this, jumpToSpot);
    connect(historyList_, &QListWidget::itemDoubleClicked, this, jumpToSpot);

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
        put(userTable_, row, 2, QString::fromUtf8(ts::userRoleName(user.role)));
        QString tags;
        for (int t = 0; t < user.interestTags.size(); ++t) {
            if (t > 0) tags += QStringLiteral("、");
            tags += toQt(user.interestTags[t]);
        }
        put(userTable_, row, 3, tags);
        // 已登录本人的计数以本地明细为准（刚改过收藏/足迹时更及时），
        // 其他人用服务器摘要计数，避免把「0 / 0」当真实数据展示。
        if (user.uid == currentUserId_) {
            put(userTable_, row, 4, QStringLiteral("%1 / %2")
                                      .arg(user.favorites.size())
                                      .arg(user.history.size()));
        } else {
            const QPair<int, int> counts = remoteCounts_.value(
                user.uid, qMakePair(user.favorites.size(), user.history.size()));
            put(userTable_, row, 4,
                QStringLiteral("%1 / %2").arg(counts.first).arg(counts.second));
        }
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

// ---------------------------------------------------------------------------
// 身份同步：session 是唯一真相，本类只做界面镜像
// ---------------------------------------------------------------------------
void MemberBMainWindow::applySessionUser(int uid) {
    currentUserId_ = (session_ != nullptr) ? session_->currentUid() : uid;

    // 推荐页的兴趣输入随身份切换（未登录时清空，回落到评分 + 热度排序）
    if (recommendInterestInput_ != nullptr) {
        QString tags;
        const ts::UserRecord* me =
            currentUserId_ > 0 ? users_.findByUid(currentUserId_) : nullptr;
        if (me != nullptr) {
            for (int i = 0; i < me->interestTags.size(); ++i) {
                if (i > 0) tags += QStringLiteral(",");
                tags += toQt(me->interestTags[i]);
            }
        }
        recommendInterestInput_->setText(tags);
    }

    refreshAccountSummary();
    refreshUserTable();
    if (catalogReady_) onRecommend();
}

// 右栏账号摘要卡：头像 / 名字 / 角色 / 计数 + 按钮文案随登录状态变化
void MemberBMainWindow::refreshAccountSummary() {
    const ts::UserRecord* me =
        (session_ != nullptr && session_->currentUid() > 0)
            ? users_.findByUid(session_->currentUid())
            : nullptr;

    if (me != nullptr) {
        const QString name = toQt(me->name);
        const bool admin = me->role == ts::UserRole::kAdmin;
        if (accountAvatarLabel_ != nullptr) {
            accountAvatarLabel_->setPixmap(
                makeAvatarPixmap(session_->avatarPathFor(me->uid), name, 64, me->uid));
        }
        if (accountNameLabel_ != nullptr) accountNameLabel_->setText(name);
        if (accountRoleLabel_ != nullptr) {
            accountRoleLabel_->setText(
                QStringLiteral("%1 · uid=%2")
                    .arg(admin ? QStringLiteral("管理员") : QStringLiteral("普通用户"))
                    .arg(me->uid));
            accountRoleLabel_->setStyleSheet(
                admin ? QStringLiteral("color:#7c3aed; font-size:12px; font-weight:700;")
                      : QStringLiteral("color:#475569; font-size:12px;"));
        }
        if (accountSummaryLabel_ != nullptr) {
            accountSummaryLabel_->setText(QStringLiteral("兴趣 %1 · 收藏 %2 · 足迹 %3")
                                              .arg(me->interestTags.size())
                                              .arg(me->favorites.size())
                                              .arg(me->history.size()));
        }
        if (authButton_ != nullptr) authButton_->setText(QStringLiteral("切换 / 注册其他账号"));
        if (logoutButton_ != nullptr) logoutButton_->setVisible(true);
    } else {
        if (accountAvatarLabel_ != nullptr) {
            accountAvatarLabel_->setPixmap(makeUserAvatarPixmap(QString(), 64, 0));
        }
        if (accountNameLabel_ != nullptr) accountNameLabel_->setText(QStringLiteral("游客（未登录）"));
        if (accountRoleLabel_ != nullptr) {
            accountRoleLabel_->setText(QStringLiteral("未登录"));
            accountRoleLabel_->setStyleSheet(QStringLiteral("color:#b91c1c; font-size:12px;"));
        }
        if (accountSummaryLabel_ != nullptr) {
            accountSummaryLabel_->setText(QStringLiteral("登录后可同步兴趣画像、收藏与足迹"));
        }
        if (authButton_ != nullptr) authButton_->setText(QStringLiteral("去登录 / 注册账号"));
        if (logoutButton_ != nullptr) logoutButton_->setVisible(false);
    }
}

void MemberBMainWindow::commitUserChange(int uid) {
    if (session_ != nullptr) {
        session_->setCurrentUser(uid, false);  // 会通过 currentUserChanged 回调回来
        return;
    }
    applySessionUser(uid);
}

void MemberBMainWindow::setInlineError(QLabel* label, QLineEdit* field, const QString& text) {
    if (label != nullptr) {
        label->setText(text);
        label->show();
    }
    if (field != nullptr) {
        field->setStyleSheet(QStringLiteral(
            "QLineEdit { border:1px solid #ef4444; border-radius:6px; padding:4px 6px; }"));
        field->setFocus();
        field->selectAll();
    }
}

void MemberBMainWindow::clearInlineError(QLabel* label, QLineEdit* field) {
    if (label != nullptr) {
        label->clear();
        label->hide();
    }
    if (field != nullptr) field->setStyleSheet(QString());
}

void MemberBMainWindow::showUserTab() {
    if (tabs_ != nullptr) tabs_->setCurrentIndex(3);
}

void MemberBMainWindow::showTab(int index) {
    if (tabs_ == nullptr) return;
    tabs_->setCurrentIndex(qBound(0, index, tabs_->count() - 1));
}

bool MemberBMainWindow::loginWithFeedback(const QString& name, const QString& password,
                                          bool remember) {
    if (session_ == nullptr) return false;
    QString error;
    if (!session_->login(name, password, &error)) {
        // 单测 / 演示脚本不需要弹窗，但把人话写进状态栏，便于 --login 失败时排查
        if (userStatusLabel_ != nullptr) {
            userStatusLabel_->setText(QStringLiteral("登录失败：%1").arg(error));
        }
        return false;
    }
    // 与登录页勾选「记住账号」等价；未勾选时清掉旧令牌，避免演示登录留下免登录
    if (remember) {
        session_->setRememberAccountOptIn(true);
        session_->rememberAccount();
    } else {
        session_->forgetRememberedAccount();
    }
    return session_->isLoggedIn();
}

void MemberBMainWindow::focusSpotByName(const QString& name) {
    if (queryKeywordInput_ == nullptr) return;
    queryKeywordInput_->setText(name);
    if (queryCategoryCombo_ != nullptr) {
        const QSignalBlocker catB(queryCategoryCombo_);
        queryCategoryCombo_->setCurrentIndex(0);
    }
    if (queryProvinceCombo_ != nullptr) {
        // 个人中心跳转是「按名直达」，地区分类归零，避免景点被地区筛掉
        const QSignalBlocker pb(queryProvinceCombo_);
        queryProvinceCombo_->setCurrentIndex(0);
        syncCityCombo(queryProvinceCombo_, queryCityCombo_);
    }
    if (queryTagInput_ != nullptr) queryTagInput_->clear();
    syncQueryQuickPills();
    if (tabs_ != nullptr) tabs_->setCurrentIndex(1);
    onQuery();
}

void MemberBMainWindow::setInterestKeyword(const QString& text) {
    if (recommendInterestInput_ == nullptr) return;
    recommendInterestInput_->setText(text);
    onRecommend();
}

bool MemberBMainWindow::selectRegion(const QString& province, const QString& city) {    if (!catalogReady_ || recommendProvinceCombo_ == nullptr) return false;
    // 允许「上海市」「浙江省」这类带后缀的写法：先归一化再查下拉
    QString normProvince;
    QString normCity;
    if (!locateRegion(province, &normProvince, &normCity)) return false;
    if (!city.isEmpty()) {
        QString cityProvince;
        QString cityName;
        if (locateRegion(city, &cityProvince, &cityName)) {
            normProvince = cityProvince;
            normCity = cityName;
        }
    }
    const int pIdx = recommendProvinceCombo_->findData(normProvince);
    if (pIdx < 0) return false;
    {
        const QSignalBlocker blocker(recommendProvinceCombo_);
        recommendProvinceCombo_->setCurrentIndex(pIdx);
        syncCityCombo(recommendProvinceCombo_, recommendCityCombo_);
    }
    if (recommendCityCombo_ != nullptr) {
        const int cIdx = normCity.isEmpty() ? 0 : recommendCityCombo_->findData(normCity);
        const QSignalBlocker blocker(recommendCityCombo_);
        recommendCityCombo_->setCurrentIndex(cIdx >= 0 ? cIdx : 0);
    }
    applyRecommendRegionFilter();
    onRecommend();

    // 查询页是同一套分类：一起切过去，避免来回切页后筛选状态互相矛盾
    if (queryProvinceCombo_ != nullptr) {
        const int qp = queryProvinceCombo_->findData(normProvince);
        {
            const QSignalBlocker blocker(queryProvinceCombo_);
            queryProvinceCombo_->setCurrentIndex(qp >= 0 ? qp : 0);
            syncCityCombo(queryProvinceCombo_, queryCityCombo_);
        }
        if (queryCityCombo_ != nullptr) {
            const QSignalBlocker blocker(queryCityCombo_);
            const int qc = normCity.isEmpty() ? 0 : queryCityCombo_->findData(normCity);
            queryCityCombo_->setCurrentIndex(qc >= 0 ? qc : 0);
        }
        onQuery();
    }

    // 周边页的园区切换：把 220 个园区也收窄到同一城市（城市名可能是「阿坝」对「阿坝藏族羌族自治州」，
    // 所以用前缀匹配而不是全等；直辖市没有市名时直接用省名试）
    const QString siteTarget = normCity.isEmpty() ? normProvince : normCity;
    if (nearbyRegionCombo_ != nullptr && !siteTarget.isEmpty()) {
        for (int i = 0; i < nearbyRegionCombo_->count(); ++i) {
            const QString data = nearbyRegionCombo_->itemData(i).toString();
            if (data.isEmpty()) continue;
            if (siteTarget.startsWith(data) || data.startsWith(siteTarget)) {
                {
                    const QSignalBlocker blocker(nearbyRegionCombo_);
                    nearbyRegionCombo_->setCurrentIndex(i);
                    rebuildNearbySiteCombo(route_.siteIndex());
                }
                // 重建时信号被屏蔽，这里显式加载新园区（否则地图与设施表还是旧园区）
                onSiteChanged(siteCombo_->currentIndex());
                break;
            }
        }
    }
    return true;
}

void MemberBMainWindow::onQuickUserSwitch(int index) {
    if (syncingUserCombo_ || quickUserCombo_ == nullptr || index < 0) return;
    const int target = quickUserCombo_->itemData(index).toInt();
    if (target == currentUserId_) return;

    if (target < 0) {
        commitUserChange(-1);
        userStatusLabel_->setText(QStringLiteral("已切换到游客身份（未登录）"));
        return;
    }

    const ts::UserRecord* targetUser = users_.findByUid(target);
    if (targetUser == nullptr) {
        refreshUserBadge();
        return;
    }

    // 身份切换必须校验口令：账号表 / 下拉框只负责“选目标”，不负责“给身份”
    bool ok = false;
    const QString password = QInputDialog::getText(
        this, QStringLiteral("切换账号"),
        QStringLiteral("请输入「%1」的口令：").arg(toQt(targetUser->name)),
        QLineEdit::Password, QString(), &ok);
    if (!ok) {
        refreshUserBadge();
        return;
    }
    // 服务器模式：切换账号同样由服务端校验口令（本地没有口令摘要）
    if (remoteReady_) {
        int remoteUid = -1;
        QString remoteError;
        if (!remote_.login(toQt(targetUser->name), password, &remoteUid, &remoteError)) {
            userStatusLabel_->setText(QStringLiteral("切换失败：%1").arg(remoteError));
            refreshUserBadge();
            return;
        }
        travel::net::RemoteUserInfo info;
        QString detailError;
        if (!remote_.fetchUser(remoteUid, &info, &detailError)) {
            userStatusLabel_->setText(QStringLiteral("切换失败：%1").arg(detailError));
            refreshUserBadge();
            return;
        }
        ts::ArrayList<std::string> tags;
        for (const QString& tag : info.interests) tags.pushBack(tag.toStdString());
        ts::ArrayList<int> favorites;
        for (int poiUid : info.favorites) favorites.pushBack(poiUid);
        ts::ArrayList<int> history;
        for (int poiUid : info.history) history.pushBack(poiUid);
        users_.upsertProfile(info.uid, info.name.toStdString(), tags, favorites, history,
                             info.role == QStringLiteral("admin") ? ts::UserRole::kAdmin
                                                                  : ts::UserRole::kUser);
        session_->setCurrentUser(info.uid, false);
        userStatusLabel_->setText(
            QStringLiteral("已切换为 %1（服务器校验）").arg(toQt(targetUser->name)));
        return;
    }

    QString error;
    if (session_ == nullptr || !session_->login(toQt(targetUser->name), password, &error)) {
        userStatusLabel_->setText(QStringLiteral("切换失败：%1").arg(error));
        refreshUserBadge();
        return;
    }
    userStatusLabel_->setText(QStringLiteral("已切换为 %1").arg(toQt(targetUser->name)));
}

void MemberBMainWindow::refreshUserBadge() {
    if (quickUserCombo_ != nullptr) {
        syncingUserCombo_ = true;
        quickUserCombo_->clear();
        quickUserCombo_->addItem(QStringLiteral("游客（未登录）"), -1);
        int activeIdx = 0;
        for (int i = 0; i < users_.userCount(); ++i) {
            const auto& u = users_.users()[i];
            const QString roleTag = (u.role == ts::UserRole::kAdmin) ? QStringLiteral("［管理员］")
                                                                     : QString();
            quickUserCombo_->addItem(
                QStringLiteral("%1%2 (uid=%3)").arg(roleTag, toQt(u.name)).arg(u.uid), u.uid);
            if (u.uid == currentUserId_) activeIdx = i + 1;
        }
        quickUserCombo_->setCurrentIndex(activeIdx);
        syncingUserCombo_ = false;
    }

    const ts::UserRecord* me = currentUserId_ > 0 ? users_.findByUid(currentUserId_) : nullptr;
    const bool admin = me != nullptr && me->role == ts::UserRole::kAdmin;

    if (userBadge_ != nullptr) {
        if (me != nullptr) {
            userBadge_->setText(QStringLiteral("已登录：%1%2")
                                    .arg(toQt(me->name),
                                         admin ? QStringLiteral("（管理员）") : QString()));
            userBadge_->setStyleSheet(QStringLiteral(
                "background:#dcfce7; color:#166534; padding:5px 12px; border-radius:12px;"
                "font-weight:700; font-size:12px;"));
        } else {
            userBadge_->setText(QStringLiteral("未登录 · 游客"));
            userBadge_->setStyleSheet(QStringLiteral(
                "background:#fee2e2; color:#991b1b; padding:5px 12px; border-radius:12px;"
                "font-weight:700; font-size:12px;"));
        }
    }

    refreshAccountSummary();
}

void MemberBMainWindow::onLogout() {
    if (session_ != nullptr) {
        const int uid = session_->currentUid();
        if (uid > 0 && remoteReady_) remote_.forgetToken(uid);
        session_->logout();
    }
    userStatusLabel_->setText(QStringLiteral("已退出登录，当前为游客身份"));
    // 登出后回到独立登录页：游客态下大部分个性化能力本就要先登录
    onAuthRequested();
}

// 「去登录 / 注册」：外壳在时切到独立登录页；单模块运行时用同一份 AuthPage 弹窗
void MemberBMainWindow::onAuthRequested() {
    if (authLauncher_) {
        authLauncher_();
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("登录 / 注册 · 智游"));
    dialog.setMinimumSize(900, 620);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* page = new AuthPage(session_, &dialog);
    page->setSkipText(QStringLiteral("关闭"));
    layout->addWidget(page);
    connect(page, &AuthPage::authenticated, &dialog,
            [&dialog]() { motion::closeDialog(&dialog, QDialog::Accepted); });
    connect(page, &AuthPage::skipRequested, &dialog,
            [&dialog]() { motion::closeDialog(&dialog, QDialog::Rejected); });
    dialog.exec();
    if (session_ != nullptr) userStatusLabel_->setText(
        session_->isLoggedIn() ? QStringLiteral("登录成功") : QStringLiteral("未登录 · 游客身份"));
}

void MemberBMainWindow::onUserRowClicked(int row, int col) {
    Q_UNUSED(col);
    if (row < 0 || row >= users_.userCount()) return;
    // 账号表只用于「查看」：不再点一行就变成任何人（那是权限模型的最大漏洞）
    const ts::UserRecord& u = users_.users()[row];
    const QString self = (u.uid == currentUserId_) ? QStringLiteral(" · 当前登录")
                                                    : QStringLiteral(" · 切换身份需输入口令");
    userStatusLabel_->setText(
        QStringLiteral("uid=%1 · %2 · 兴趣 %3 个 · 收藏 %4 · 足迹 %5%6")
            .arg(u.uid)
            .arg(QString::fromUtf8(ts::userRoleName(u.role)))
            .arg(u.interestTags.size())
            .arg(u.favorites.size())
            .arg(u.history.size())
            .arg(self));
}

void MemberBMainWindow::onSaveInterests() {
    if (currentUserId_ <= 0) {
        userStatusLabel_->setText(QStringLiteral("请先登录后再维护兴趣画像"));
        return;
    }
    ts::ArrayList<std::string> tags;
    QString joined;
    if (interestList_ != nullptr) {
        for (int i = 0; i < interestList_->count(); ++i) {
            const QString t = interestList_->item(i)->text().trimmed();
            if (!t.isEmpty()) {
                tags.pushBack(t.toStdString());
                if (!joined.isEmpty()) joined += QStringLiteral(",");
                joined += t;
            }
        }
    }
    QString error;
    if (session_ != nullptr) {
        // 走 session：统一同步服务器 + 落盘 + 广播，其它页面（推荐 / 个人中心）同步刷新
        QStringList tagList;
        for (const QString& t : joined.split(QStringLiteral(","), Qt::SkipEmptyParts)) {
            tagList.append(t.trimmed());
        }
        if (!session_->setInterests(tagList, &error)) {
            userStatusLabel_->setText(QStringLiteral("画像保存失败：%1").arg(error));
            refreshUserTable();
            return;
        }
    } else {
        users_.setInterests(currentUserId_, tags);
        if (remoteReady_) {
            QStringList pushTags;
            for (int i = 0; i < tags.size(); ++i) pushTags << toQt(tags[i]);
            QString syncError;
            if (!remote_.pushInterests(currentUserId_, pushTags, &syncError)) {
                userStatusLabel_->setText(
                    QStringLiteral("画像已存本地，但同步服务器失败：%1").arg(syncError));
                refreshUserTable();
                return;
            }
        }
    }
    if (recommendInterestInput_ != nullptr && !joined.isEmpty()) {
        recommendInterestInput_->setText(joined);
    }
    userStatusLabel_->setText(
        QStringLiteral("兴趣画像已保存%1（共 %2 个标签），已同步推荐页")
            .arg(remoteReady_ ? QStringLiteral("到服务器") : QStringLiteral("到本地文件"))
            .arg(tags.size()));
    refreshUserTable();
    if (catalogReady_) onRecommend();
}

void MemberBMainWindow::onSaveUsersToDisk() {
    // 所有变更已经自动落盘，这里的按钮是给管理员做「立即确认」用的
    if (currentUserId_ <= 0 || !users_.isAdmin(currentUserId_)) {
        userStatusLabel_->setText(
            QStringLiteral("权限不足：只有管理员可以手动整表落盘（普通用户的变更已自动保存）"));
        return;
    }

    // 服务器模式下账号数据以服务器为准，这里显式把本地视图推回服务器，
    // 同时保留本地 CSV 快照（离线回退用）。
    if (remoteReady_) {
        for (int i = 0; i < users_.userCount(); ++i) {
            syncProfileToServer(users_.users()[i].uid);
        }
    }
    if (usersPath_.isEmpty()) {
        userStatusLabel_->setText(remoteReady_
            ? QStringLiteral("已将 %1 个用户的画像同步到服务器（本地无 CSV 快照）").arg(users_.userCount())
            : QStringLiteral("未找到 data/users/users.csv，无法保存"));
        return;
    }
    QString error;
    if (session_ == nullptr || !session_->persist(&error)) {
        userStatusLabel_->setText(QStringLiteral("保存失败：%1").arg(error));
        return;
    }
    userStatusLabel_->setText(
        QStringLiteral("已写入 %1 个用户%2")
            .arg(users_.userCount())
            .arg(remoteReady_ ? QStringLiteral("（服务器 + 本地快照 %1）").arg(usersPath_)
                              : QStringLiteral("到 %1").arg(usersPath_)));
}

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
    // 园区下拉现在按地区过滤，索引不再等于站点号，用 itemData 反查
    if (siteCombo_ != nullptr) {
        const int campusPos = siteCombo_->findData(100);
        if (campusPos >= 0) siteCombo_->setCurrentIndex(campusPos);
    }
    if (nearbyPoiCombo_->count() > 0) nearbyPoiCombo_->setCurrentIndex(0);
    onNearbyQuery();
    // 底图瓦片是异步下载的，截图前给实景图一点时间（真实使用时不阻塞界面）
    {
        QEventLoop loop;
        QTimer::singleShot(2600, &loop, &QEventLoop::quit);
        loop.exec();
    }
    QApplication::processEvents();
    grab().save(outDir + QStringLiteral("/tab3_nearby.png"));

    // ④ 多用户：登录演示账号（表单已独立，这里直接走 session 的完整校验路径）
    tabs_->setCurrentIndex(3);
    loginWithFeedback(QStringLiteral("xiaoyu"), QStringLiteral("demo1234"));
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
