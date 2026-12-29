// src/ui/personal_center_page.cpp
#include "personal_center_page.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "app_icons.h"
#include "app_settings.h"
#include "app_theme.h"
#include "diary_art_widgets.h"
#include "motion.h"
#include "personal_art_widgets.h"
#include "remote_store.h"
#include "services/user_service.h"
#include "splash_screen.h"
#include "storage/attraction_catalog.h"
#include "theme.h"
#include "user_session.h"

namespace travel::ui {

namespace {

constexpr int kMinWinWidth = 1180;
constexpr int kMinWinHeight = 740;

QString toQt(const std::string& text) { return QString::fromStdString(text); }

void clearLayoutItems(QLayout* layout) {
    if (!layout) return;
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        } else if (QLayout* child = item->layout()) {
            clearLayoutItems(child);
        }
        delete item;
    }
}

QFrame* makeSurfaceCard(QWidget* parent = nullptr) {
    auto* card = new QFrame(parent);
    ThemeManager::instance().setSheet(
        card, QStringLiteral("QFrame { background:#FFFFFF; border:1px solid #E2E8F0; "
                             "border-radius:14px; }"));
    return card;
}

QLabel* makeCardTitle(const QString& text, QWidget* parent = nullptr) {
    auto* lbl = new QLabel(text, parent);
    ThemeManager::instance().setSheet(
        lbl, QStringLiteral("QLabel { color:#0F172A; font-size:15px; font-weight:800; "
                            "background:transparent; border:none; }"));
    return lbl;
}

QLabel* makeSubHint(const QString& text, QWidget* parent = nullptr) {
    auto* lbl = new QLabel(text, parent);
    lbl->setWordWrap(true);
    ThemeManager::instance().setSheet(
        lbl, QStringLiteral("QLabel { color:#475569; font-size:12px; "
                            "background:transparent; border:none; }"));
    return lbl;
}

QString scaleFitsReason(double factor) {
    const QScreen* screen = QGuiApplication::primaryScreen();
    if (screen == nullptr) return QString();
    const QRect avail = screen->availableGeometry();
    const int logicalW = static_cast<int>(avail.width() / factor);
    const int logicalH = static_cast<int>(avail.height() / factor);
    if (logicalW >= kMinWinWidth && logicalH >= kMinWinHeight) return QString();
    return QStringLiteral("当前屏幕可用 %1×%2，选 %3% 后仅剩 %4×%5，窗口可能超出屏幕。")
        .arg(avail.width())
        .arg(avail.height())
        .arg(static_cast<int>(factor * 100.0 + 0.5))
        .arg(logicalW)
        .arg(logicalH);
}

double runningUiScale() {
    const QString env = qEnvironmentVariable("QT_SCALE_FACTOR").trimmed();
    if (env.isEmpty()) return 1.0;
    bool ok = false;
    const double value = env.toDouble(&ok);
    return ok && value > 0.0 ? value : 1.0;
}

const QStringList& presetTravelTags() {
    static const QStringList kTags = {
        QStringLiteral("山"),       QStringLiteral("湖泊"),     QStringLiteral("博物馆"),
        QStringLiteral("古老城镇"), QStringLiteral("宫殿"),     QStringLiteral("寺庙"),
        QStringLiteral("岛屿"),     QStringLiteral("保护区"),   QStringLiteral("主题公园"),
        QStringLiteral("摄影"),     QStringLiteral("美食"),     QStringLiteral("亲子"),
        QStringLiteral("徒步"),     QStringLiteral("海滨"),     QStringLiteral("自驾"),
        QStringLiteral("人文"),
    };
    return kTags;
}

QString computeExplorerRank(int tags, int favs, int hist, int works) {
    const int score = tags * 3 + favs * 5 + hist * 2 + works * 10;
    if (score >= 80) return QStringLiteral("Lv.4 智游领航员");
    if (score >= 45) return QStringLiteral("Lv.3 资深探索家");
    if (score >= 18) return QStringLiteral("Lv.2 山海行者");
    return QStringLiteral("Lv.1 启程旅者");
}

void attachPasswordVisibilityToggle(QLineEdit* edit) {
    if (!edit) return;
    edit->setEchoMode(QLineEdit::Password);
    auto iconColor = []() {
        return ThemeManager::instance().isDark() ? QColor("#CBD5E1") : QColor("#64748B");
    };
    auto* act = edit->addAction(
        QIcon(makeProfileIconPixmap(ProfileIconKind::Eye, 15, iconColor())),
        QLineEdit::TrailingPosition);
    act->setToolTip(QStringLiteral("显示 / 隐藏口令"));
    auto updateIcon = [edit, act, iconColor]() {
        const bool showing = (edit->echoMode() == QLineEdit::Normal);
        act->setIcon(QIcon(makeProfileIconPixmap(
            showing ? ProfileIconKind::EyeOff : ProfileIconKind::Eye, 15, iconColor())));
    };
    QObject::connect(act, &QAction::triggered, edit, [edit, updateIcon]() {
        const bool showing = (edit->echoMode() == QLineEdit::Normal);
        edit->setEchoMode(showing ? QLineEdit::Password : QLineEdit::Normal);
        updateIcon();
    });
    QObject::connect(&ThemeManager::instance(), &ThemeManager::themeChanged, edit,
                     [updateIcon]() { updateIcon(); });
}

}  // namespace

PersonalCenterPage::PersonalCenterPage(UserSession* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("PersonalCenterRoot"));
    ThemeManager::instance().setSheet(
        this, QStringLiteral("QWidget#PersonalCenterRoot { background-color:%1; }")
                  .arg(QString::fromUtf8(bg::kCanvas)));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    stack_ = new QStackedWidget(this);
    loggedOutPage_ = buildLoggedOutPage();
    loggedInPage_ = buildLoggedInPage();
    settingsPage_ = buildSettingsPage();
    stack_->addWidget(loggedOutPage_);
    stack_->addWidget(loggedInPage_);
    stack_->addWidget(settingsPage_);
    root->addWidget(stack_);

    if (session_ != nullptr) {
        connect(session_, &UserSession::currentUserChanged, this, [this](int) {
            cachedSocialUid_ = -1;
            hasSocialProfile_ = false;
            refresh();
        });
        connect(session_, &UserSession::profileChanged, this, [this](int) { refresh(); });
        connect(session_, &UserSession::usersChanged, this, [this]() { refresh(); });
        connect(session_, &UserSession::remoteBackendChanged, this, [this](bool, const QString&) {
            cachedSocialUid_ = -1;
            hasSocialProfile_ = false;
            refresh();
        });
    }
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() {
        syncThemeIcons();
        refreshPersonaTab();
    });
    syncThemeIcons();
    refresh();
}

void PersonalCenterPage::setCatalog(const ts::AttractionCatalog* catalog) {
    catalog_ = catalog;
    refreshSpotGrids();
    refreshPersonaTab();
}

void PersonalCenterPage::setLocalDiaryHandlers(LocalDiaryListFn listFn,
                                               LocalDiaryDeleteFn deleteFn) {
    localDiaryListFn_ = std::move(listFn);
    localDiaryDeleteFn_ = std::move(deleteFn);
}

// ---------------------------------------------------------------------------
// 1. 未登录态：现代欢迎引导卡
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildLoggedOutPage() {
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(24, 24, 24, 24);
    outer->addStretch(1);

    auto* card = makeSurfaceCard(page);
    card->setMaximumWidth(540);
    applyCardShadow(card, 20, 5, 24);

    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(34, 34, 34, 30);
    lay->setSpacing(14);

    auto* avatar = new QLabel(card);
    avatar->setPixmap(makeUserAvatarPixmap(QString(), 78, 0));
    avatar->setAlignment(Qt::AlignCenter);
    lay->addWidget(avatar);

    auto* title = new QLabel(QStringLiteral("开启你的专属旅行空间"), card);
    title->setAlignment(Qt::AlignCenter);
    ThemeManager::instance().setSheet(
        title, QStringLiteral("QLabel { color:#0F172A; font-size:21px; font-weight:800; "
                              "background:transparent; border:none; }"));
    lay->addWidget(title);

    auto* desc = makeSubHint(
        QStringLiteral("登录后即可管理旅行兴趣画像、收藏心仪景点、回顾足迹轨迹，并在云端实时同步社区游记与互动。"),
        card);
    desc->setAlignment(Qt::AlignCenter);
    lay->addWidget(desc);

    auto* perksRow = new QHBoxLayout();
    perksRow->setSpacing(8);
    perksRow->addStretch(1);
    for (const QString& perk : {QStringLiteral("兴趣画像同步"), QStringLiteral("收藏与足迹"),
                                QStringLiteral("旅友互动动态"), QStringLiteral("深浅双主题")}) {
        auto* chip = new QLabel(perk, card);
        ThemeManager::instance().setSheet(
            chip, QStringLiteral("QLabel { background:#EFF6FF; color:#1D4ED8; "
                                 "border:1px solid #DBEAFE; border-radius:10px; "
                                 "padding:3px 10px; font-size:11px; font-weight:700; }"));
        perksRow->addWidget(chip);
    }
    perksRow->addStretch(1);
    lay->addLayout(perksRow);

    auto* loginBtn = new QPushButton(QStringLiteral("立即登录 / 注册账号"), card);
    loginBtn->setFixedHeight(42);
    loginBtn->setMinimumWidth(220);
    loginBtn->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().markDarkScope(loginBtn);
    loginBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "stop:0 #2563EB, stop:1 #3B82F6); color:#FFFFFF; border:none; "
        "border-radius:21px; min-height:40px; max-height:42px; padding:0px 24px; "
        "font-size:13.5px; font-weight:800; }"
        "QPushButton:hover { background:#1D4ED8; }"));
    connect(loginBtn, &QPushButton::clicked, this, &PersonalCenterPage::loginRequested);
    lay->addWidget(loginBtn, 0, Qt::AlignHCenter);

    auto* settingsLink = new QPushButton(QStringLiteral("进入本机偏好设置（主题 / 开屏 / 缩放）"), card);
    settingsLink->setCursor(Qt::PointingHandCursor);
    settingsLink->setFlat(true);
    ThemeManager::instance().setSheet(
        settingsLink, QStringLiteral(
                          "QPushButton { border:none; background:transparent; color:#2563EB; "
                          "font-size:12px; font-weight:700; padding:4px 8px; }"
                          "QPushButton:hover { color:#1D4ED8; text-decoration:underline; }"));
    connect(settingsLink, &QPushButton::clicked, this, &PersonalCenterPage::showSettingsPage);
    lay->addWidget(settingsLink, 0, Qt::AlignHCenter);

    outer->addWidget(card, 0, Qt::AlignHCenter);
    outer->addStretch(1);
    return page;
}

// ---------------------------------------------------------------------------
// 2. 已登录态主框架：横幅 + 4 枚可点击统计卡 + 5 栏滑动工作区
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildLoggedInPage() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(20, 14, 20, 16);
    root->setSpacing(12);

    // 顶部艺术化身份横幅
    heroBanner_ = new ProfileHeroBanner(page);
    applyCardShadow(heroBanner_, 20, 5, 24);
    connect(heroBanner_, &ProfileHeroBanner::changeAvatarClicked, this,
            &PersonalCenterPage::onChangeAvatar);
    connect(heroBanner_, &ProfileHeroBanner::resetAvatarClicked, this,
            &PersonalCenterPage::onResetAvatar);
    connect(heroBanner_, &ProfileHeroBanner::toggleThemeClicked, this,
            &PersonalCenterPage::onQuickToggleTheme);
    connect(heroBanner_, &ProfileHeroBanner::settingsClicked, this,
            &PersonalCenterPage::showSettingsPage);
    connect(heroBanner_, &ProfileHeroBanner::logoutClicked, this, [this]() {
        if (session_ != nullptr) session_->logout();
    });
    root->addWidget(heroBanner_);

    // 4 枚可点击概览统计卡
    auto* statsRow = new QHBoxLayout();
    statsRow->setSpacing(12);

    tileTags_ = new ProfileStatTile(ProfileIconKind::Tag, QStringLiteral("兴趣画像标签"),
                                    QColor("#2563EB"), page);
    tileFavs_ = new ProfileStatTile(ProfileIconKind::HeartFilled, QStringLiteral("我的收藏景点"),
                                    QColor("#E11D48"), page);
    tileHist_ = new ProfileStatTile(ProfileIconKind::Footprint, QStringLiteral("浏览足迹记录"),
                                    QColor("#059669"), page);
    tileActivity_ = new ProfileStatTile(ProfileIconKind::Sparkle, QStringLiteral("社区动态与粉丝"),
                                        QColor("#7C3AED"), page);

    connect(tileTags_, &ProfileStatTile::clicked, this, [this]() { tabBar_->setCurrentIndex(0); });
    connect(tileFavs_, &ProfileStatTile::clicked, this, [this]() { tabBar_->setCurrentIndex(1); });
    connect(tileHist_, &ProfileStatTile::clicked, this, [this]() { tabBar_->setCurrentIndex(2); });
    connect(tileActivity_, &ProfileStatTile::clicked, this,
            [this]() { tabBar_->setCurrentIndex(3); });

    statsRow->addWidget(tileTags_, 1);
    statsRow->addWidget(tileFavs_, 1);
    statsRow->addWidget(tileHist_, 1);
    statsRow->addWidget(tileActivity_, 1);
    root->addLayout(statsRow);

    // 5 栏滑动分段导航条
    tabBar_ = new ProfileTabBar(
        {
            {ProfileIconKind::Compass, QStringLiteral("旅行档案"), -1},
            {ProfileIconKind::HeartFilled, QStringLiteral("我的收藏"), 0},
            {ProfileIconKind::Footprint, QStringLiteral("浏览足迹"), 0},
            {ProfileIconKind::Diary, QStringLiteral("我的动态"), 0},
            {ProfileIconKind::Shield, QStringLiteral("账号安全"), -1},
        },
        page);
    connect(tabBar_, &ProfileTabBar::currentChanged, this, [this](int index) {
        motion::switchStack(subStack_, index, motion::Axis::Horizontal);
        if (index == 3 && !hasSocialProfile_) {
            refreshActivityTab(true);
        }
    });
    root->addWidget(tabBar_);

    // 5 个子页面堆栈
    subStack_ = new QStackedWidget(page);
    subStack_->addWidget(buildPersonaTab());
    subStack_->addWidget(buildFavoritesTab());
    subStack_->addWidget(buildHistoryTab());
    subStack_->addWidget(buildActivityTab());
    subStack_->addWidget(buildSecurityTab());
    root->addWidget(subStack_, 1);

    return page;
}

// ---------------------------------------------------------------------------
// Sub-Tab 0: 旅行档案（交互式标签胶囊 + 热门推荐池 + 近期足迹速览 + 社交名片）
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildPersonaTab() {
    auto* page = new QWidget(this);
    auto* row = new QHBoxLayout(page);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(14);

    // 左侧：兴趣画像编辑卡
    auto* leftCard = makeSurfaceCard(page);
    auto* leftLay = new QVBoxLayout(leftCard);
    leftLay->setContentsMargins(18, 16, 18, 16);
    leftLay->setSpacing(12);

    auto* headRow = new QHBoxLayout();
    headRow->addWidget(makeCardTitle(QStringLiteral("旅行兴趣画像"), leftCard));
    headRow->addStretch(1);
    personaTipLabel_ = new QLabel(QStringLiteral("已自动同步推荐引擎"), leftCard);
    ThemeManager::instance().setSheet(
        personaTipLabel_, QStringLiteral(
                              "QLabel { background:#ECFDF5; color:#047857; border:1px solid #A7F3D0; "
                              "border-radius:10px; padding:2px 10px; font-size:11px; font-weight:700; }"));
    headRow->addWidget(personaTipLabel_);
    leftLay->addLayout(headRow);

    leftLay->addWidget(makeSubHint(
        QStringLiteral("定制你的旅行偏好标签（最多 12 个），点选下方热门标签或自定义输入即可实时生效。"),
        leftCard));

    // 已选标签区（动态渲染可点击 × 移除胶囊）
    activeTagsBox_ = new QWidget(leftCard);
    ThemeManager::instance().setSheet(
        activeTagsBox_, QStringLiteral("QWidget { background:transparent; }"));
    auto* activeLay = new QVBoxLayout(activeTagsBox_);
    activeLay->setContentsMargins(0, 0, 0, 0);
    activeLay->setSpacing(6);
    leftLay->addWidget(activeTagsBox_);

    // 自定义添加行
    auto* addRow = new QHBoxLayout();
    addRow->setSpacing(8);
    tagInput_ = new QLineEdit(leftCard);
    tagInput_->setPlaceholderText(QStringLiteral("自定义兴趣标签，如「江南古镇」「日出云海」..."));
    tagInput_->setFixedHeight(36);
    tagInput_->setClearButtonEnabled(true);
    ThemeManager::instance().setSheet(
        tagInput_, QStringLiteral(
                       "QLineEdit { background:#F8FAFC; color:#0F172A; border:1px solid #CBD5E1; "
                       "border-radius:18px; padding:0px 14px; font-size:12.5px; }"
                       "QLineEdit:focus { background:#FFFFFF; border:1.5px solid #2563EB; }"));
    connect(tagInput_, &QLineEdit::returnPressed, this, &PersonalCenterPage::onAddCustomTag);

    auto* addBtn = new QPushButton(QStringLiteral("添加标签"), leftCard);
    addBtn->setCursor(Qt::PointingHandCursor);
    addBtn->setFixedHeight(36);
    addBtn->setIcon(QIcon(makeProfileIconPixmap(ProfileIconKind::Plus, 13, Qt::white)));
    addBtn->setIconSize(QSize(13, 13));
    ThemeManager::instance().markDarkScope(addBtn);
    addBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:#2563EB; color:#FFFFFF; border:none; "
        "border-radius:18px; min-height:34px; max-height:36px; padding:0px 16px; "
        "font-size:12px; font-weight:700; }"
        "QPushButton:hover { background:#1D4ED8; }"));
    connect(addBtn, &QPushButton::clicked, this, &PersonalCenterPage::onAddCustomTag);

    addRow->addWidget(tagInput_, 1);
    addRow->addWidget(addBtn);
    leftLay->addLayout(addRow);

    // 分隔线
    auto* sep = new QFrame(leftCard);
    sep->setFrameShape(QFrame::HLine);
    ThemeManager::instance().setSheet(sep, QStringLiteral("QFrame { color:#E2E8F0; }"));
    leftLay->addWidget(sep);

    auto* presetTitle = new QLabel(QStringLiteral("热门旅行标签 · 一键点选"), leftCard);
    ThemeManager::instance().setSheet(
        presetTitle, QStringLiteral("QLabel { color:#334155; font-size:12.5px; font-weight:700; "
                                    "background:transparent; border:none; }"));
    leftLay->addWidget(presetTitle);

    presetTagsBox_ = new QWidget(leftCard);
    ThemeManager::instance().setSheet(
        presetTagsBox_, QStringLiteral("QWidget { background:transparent; }"));
    auto* presetGrid = new QGridLayout(presetTagsBox_);
    presetGrid->setContentsMargins(0, 0, 0, 0);
    presetGrid->setHorizontalSpacing(8);
    presetGrid->setVerticalSpacing(8);
    for (int c = 0; c < 4; ++c) presetGrid->setColumnStretch(c, 1);
    leftLay->addWidget(presetTagsBox_);
    leftLay->addStretch(1);

    // 底部：画像状态与推荐联动说明条
    auto* personaFooter = new QFrame(leftCard);
    ThemeManager::instance().setSheet(
        personaFooter, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                      "border-radius:11px; }"));
    auto* pfl = new QHBoxLayout(personaFooter);
    pfl->setContentsMargins(12, 9, 12, 9);
    pfl->setSpacing(10);
    personaQuotaLabel_ = new QLabel(QStringLiteral("已选 0 / 12 个标签 · 用于个性化景点排序与 AI 行程建议"),
                                    personaFooter);
    personaQuotaLabel_->setWordWrap(true);
    ThemeManager::instance().setSheet(
        personaQuotaLabel_, QStringLiteral("QLabel { color:#475569; font-size:11.5px; "
                                           "background:transparent; border:none; }"));
    clearTagsBtn_ = new QPushButton(QStringLiteral("清空标签"), personaFooter);
    clearTagsBtn_->setCursor(Qt::PointingHandCursor);
    clearTagsBtn_->setFixedHeight(26);
    ThemeManager::instance().setSheet(
        clearTagsBtn_, QStringLiteral(
                           "QPushButton { background:transparent; color:#E11D48; "
                           "border:1px solid #FECDD3; border-radius:13px; "
                           "min-height:24px; max-height:26px; padding:0px 10px; "
                           "font-size:11px; font-weight:700; }"
                           "QPushButton:hover { background:#FFF1F2; }"));
    connect(clearTagsBtn_, &QPushButton::clicked, this, [this]() {
        applyInterestsChange({}, QStringLiteral("已清空全部兴趣标签"));
    });
    pfl->addWidget(personaQuotaLabel_, 1);
    pfl->addWidget(clearTagsBtn_);
    leftLay->addWidget(personaFooter);

    row->addWidget(leftCard, 3);

    // 右侧：近期足迹速览 + 社区名片摘要
    auto* rightCol = new QVBoxLayout();
    rightCol->setSpacing(12);

    // 近期足迹速览卡
    auto* recentCard = makeSurfaceCard(page);
    auto* recLay = new QVBoxLayout(recentCard);
    recLay->setContentsMargins(16, 14, 16, 14);
    recLay->setSpacing(9);

    auto* recHead = new QHBoxLayout();
    recHead->addWidget(makeCardTitle(QStringLiteral("近期足迹速览"), recentCard));
    recHead->addStretch(1);
    auto* allHistBtn = new QPushButton(QStringLiteral("查看全部 →"), recentCard);
    allHistBtn->setCursor(Qt::PointingHandCursor);
    allHistBtn->setFlat(true);
    ThemeManager::instance().setSheet(
        allHistBtn, QStringLiteral(
                        "QPushButton { border:none; background:transparent; color:#2563EB; "
                        "font-size:12px; font-weight:700; padding:2px 4px; }"
                        "QPushButton:hover { color:#1D4ED8; }"));
    connect(allHistBtn, &QPushButton::clicked, this, [this]() { tabBar_->setCurrentIndex(2); });
    recHead->addWidget(allHistBtn);
    recLay->addLayout(recHead);

    recentHistPreviewLayout_ = new QVBoxLayout();
    recentHistPreviewLayout_->setSpacing(7);
    recLay->addLayout(recentHistPreviewLayout_, 1);
    rightCol->addWidget(recentCard, 3);

    // 社区影响力摘要卡
    auto* socialCard = makeSurfaceCard(page);
    auto* socLay = new QVBoxLayout(socialCard);
    socLay->setContentsMargins(16, 14, 16, 14);
    socLay->setSpacing(10);

    auto* socHead = new QHBoxLayout();
    socHead->addWidget(makeCardTitle(QStringLiteral("社区社交名片"), socialCard));
    socHead->addStretch(1);
    auto* openActBtn = new QPushButton(QStringLiteral("我的动态 →"), socialCard);
    openActBtn->setCursor(Qt::PointingHandCursor);
    openActBtn->setFlat(true);
    ThemeManager::instance().setSheet(
        openActBtn, QStringLiteral(
                        "QPushButton { border:none; background:transparent; color:#7C3AED; "
                        "font-size:12px; font-weight:700; padding:2px 4px; }"
                        "QPushButton:hover { color:#6D28D9; }"));
    connect(openActBtn, &QPushButton::clicked, this, [this]() { tabBar_->setCurrentIndex(3); });
    socHead->addWidget(openActBtn);
    socLay->addLayout(socHead);

    auto* socGrid = new QHBoxLayout();
    socGrid->setSpacing(8);
    auto makeMiniStat = [&](const QString& cap, QLabel** outNum) {
        auto* box = new QFrame(socialCard);
        ThemeManager::instance().setSheet(
            box, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                "border-radius:10px; }"));
        auto* bl = new QVBoxLayout(box);
        bl->setContentsMargins(6, 9, 6, 9);
        bl->setSpacing(2);
        auto* num = new QLabel(QStringLiteral("--"), box);
        num->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            num, QStringLiteral("QLabel { color:#0F172A; font-size:16px; font-weight:800; "
                                "background:transparent; border:none; }"));
        auto* c = new QLabel(cap, box);
        c->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            c, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                              "background:transparent; border:none; }"));
        bl->addWidget(num);
        bl->addWidget(c);
        *outNum = num;
        return box;
    };
    socGrid->addWidget(makeMiniStat(QStringLiteral("粉丝"), &socialFollowerVal_), 1);
    socGrid->addWidget(makeMiniStat(QStringLiteral("关注"), &socialFollowingVal_), 1);
    socGrid->addWidget(makeMiniStat(QStringLiteral("游记"), &socialDiariesVal_), 1);
    socGrid->addWidget(makeMiniStat(QStringLiteral("评论"), &socialCommentsVal_), 1);
    socLay->addLayout(socGrid);

    socialSyncNote_ = makeSubHint(QStringLiteral("连接云端后自动同步旅友广场粉丝与内容数据"), socialCard);
    socLay->addWidget(socialSyncNote_);
    rightCol->addWidget(socialCard, 2);

    row->addLayout(rightCol, 2);
    return page;
}

// ---------------------------------------------------------------------------
// Sub-Tab 1: 我的收藏
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildFavoritesTab() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    auto* bar = makeSurfaceCard(page);
    auto* bl = new QHBoxLayout(bar);
    bl->setContentsMargins(14, 10, 14, 10);
    bl->setSpacing(10);

    favSearchInput_ = new QLineEdit(bar);
    favSearchInput_->setPlaceholderText(QStringLiteral("搜索收藏的景点名称、所在地区或特色标签..."));
    favSearchInput_->setClearButtonEnabled(true);
    favSearchInput_->setFixedHeight(34);
    ThemeManager::instance().setSheet(
        favSearchInput_, QStringLiteral(
                             "QLineEdit { background:#F8FAFC; color:#0F172A; "
                             "border:1px solid #CBD5E1; border-radius:17px; "
                             "padding:0px 14px; font-size:12.5px; }"
                             "QLineEdit:focus { background:#FFFFFF; border:1.5px solid #2563EB; }"));
    connect(favSearchInput_, &QLineEdit::textChanged, this, [this]() { refreshSpotGrids(); });

    favSummaryLabel_ = makeSubHint(QString(), bar);
    bl->addWidget(favSearchInput_, 1);
    bl->addWidget(favSummaryLabel_);
    root->addWidget(bar);

    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ThemeManager::instance().setSheet(
        scroll, QStringLiteral("QScrollArea { background:transparent; border:none; }"));

    auto* host = new QWidget(scroll);
    ThemeManager::instance().setSheet(host, QStringLiteral("QWidget { background:transparent; }"));
    favGrid_ = new QGridLayout(host);
    favGrid_->setContentsMargins(2, 2, 6, 12);
    favGrid_->setHorizontalSpacing(12);
    favGrid_->setVerticalSpacing(12);
    favGrid_->setAlignment(Qt::AlignTop);
    favGrid_->setColumnStretch(0, 1);
    favGrid_->setColumnStretch(1, 1);
    scroll->setWidget(host);
    root->addWidget(scroll, 1);

    return page;
}

// ---------------------------------------------------------------------------
// Sub-Tab 2: 浏览足迹
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildHistoryTab() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    auto* bar = makeSurfaceCard(page);
    auto* bl = new QHBoxLayout(bar);
    bl->setContentsMargins(14, 10, 14, 10);
    bl->setSpacing(10);

    histSearchInput_ = new QLineEdit(bar);
    histSearchInput_->setPlaceholderText(QStringLiteral("搜索浏览过的景点、地区或分类..."));
    histSearchInput_->setClearButtonEnabled(true);
    histSearchInput_->setFixedHeight(34);
    ThemeManager::instance().setSheet(
        histSearchInput_, QStringLiteral(
                              "QLineEdit { background:#F8FAFC; color:#0F172A; "
                              "border:1px solid #CBD5E1; border-radius:17px; "
                              "padding:0px 14px; font-size:12.5px; }"
                              "QLineEdit:focus { background:#FFFFFF; border:1.5px solid #2563EB; }"));
    connect(histSearchInput_, &QLineEdit::textChanged, this, [this]() { refreshSpotGrids(); });

    histSummaryLabel_ = makeSubHint(QString(), bar);
    bl->addWidget(histSearchInput_, 1);
    bl->addWidget(histSummaryLabel_);
    root->addWidget(bar);

    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ThemeManager::instance().setSheet(
        scroll, QStringLiteral("QScrollArea { background:transparent; border:none; }"));

    auto* host = new QWidget(scroll);
    ThemeManager::instance().setSheet(host, QStringLiteral("QWidget { background:transparent; }"));
    histGrid_ = new QGridLayout(host);
    histGrid_->setContentsMargins(2, 2, 6, 12);
    histGrid_->setHorizontalSpacing(12);
    histGrid_->setVerticalSpacing(12);
    histGrid_->setAlignment(Qt::AlignTop);
    histGrid_->setColumnStretch(0, 1);
    histGrid_->setColumnStretch(1, 1);
    scroll->setWidget(host);
    root->addWidget(scroll, 1);

    return page;
}

// ---------------------------------------------------------------------------
// Sub-Tab 3: 我的动态（游记作品 + 互动评论）
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildActivityTab() {
    auto* page = new QWidget(this);
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    auto* headCard = makeSurfaceCard(page);
    auto* hl = new QHBoxLayout(headCard);
    hl->setContentsMargins(16, 10, 16, 10);
    hl->setSpacing(10);

    actSummaryLabel_ = makeSubHint(QStringLiteral("正在同步你在社区发布的游记与互动评论..."), headCard);
    syncActivityBtn_ = new QPushButton(QStringLiteral("刷新动态"), headCard);
    syncActivityBtn_->setCursor(Qt::PointingHandCursor);
    syncActivityBtn_->setFixedHeight(30);
    syncActivityBtn_->setIconSize(QSize(13, 13));
    ThemeManager::instance().setSheet(
        syncActivityBtn_, QStringLiteral(
                              "QPushButton { background:#EFF6FF; color:#1D4ED8; border:1px solid #BFDBFE; "
                              "border-radius:15px; min-height:28px; max-height:30px; padding:0px 13px; "
                              "font-size:12px; font-weight:700; }"
                              "QPushButton:hover { background:#DBEAFE; }"));
    connect(syncActivityBtn_, &QPushButton::clicked, this, [this]() { refreshActivityTab(true); });

    hl->addWidget(actSummaryLabel_, 1);
    hl->addWidget(syncActivityBtn_);
    root->addWidget(headCard);

    auto* cols = new QHBoxLayout();
    cols->setSpacing(12);

    auto makeScrollCol = [&](const QString& title, QVBoxLayout** outLayout) {
        auto* card = makeSurfaceCard(page);
        auto* vl = new QVBoxLayout(card);
        vl->setContentsMargins(16, 14, 16, 14);
        vl->setSpacing(10);
        vl->addWidget(makeCardTitle(title, card));

        auto* sa = new QScrollArea(card);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        ThemeManager::instance().setSheet(
            sa, QStringLiteral("QScrollArea { background:transparent; border:none; }"));
        auto* host = new QWidget(sa);
        ThemeManager::instance().setSheet(
            host, QStringLiteral("QWidget { background:transparent; }"));
        auto* listLay = new QVBoxLayout(host);
        listLay->setContentsMargins(0, 2, 4, 4);
        listLay->setSpacing(8);
        listLay->setAlignment(Qt::AlignTop);
        sa->setWidget(host);
        vl->addWidget(sa, 1);

        *outLayout = listLay;
        return card;
    };

    cols->addWidget(makeScrollCol(QStringLiteral("我发布的游记"), &actDiariesLayout_), 1);
    cols->addWidget(makeScrollCol(QStringLiteral("我的互动评论"), &actCommentsLayout_), 1);
    root->addLayout(cols, 1);

    return page;
}

// ---------------------------------------------------------------------------
// Sub-Tab 4: 账号与安全
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildSecurityTab() {
    auto* page = new QWidget(this);
    auto* row = new QHBoxLayout(page);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(14);

    // 左侧：修改口令卡
    auto* pwdCard = makeSurfaceCard(page);
    auto* pl = new QVBoxLayout(pwdCard);
    pl->setContentsMargins(20, 18, 20, 18);
    pl->setSpacing(10);

    pl->addWidget(makeCardTitle(QStringLiteral("修改登录口令"), pwdCard));
    pwdHint_ = makeSubHint(
        QStringLiteral("改密后按新盐重算安全摘要并立即生效，旧口令自动作废。"), pwdCard);
    pl->addWidget(pwdHint_);

    const QString inputQss = QStringLiteral(
        "QLineEdit { background:#F8FAFC; color:#0F172A; border:1px solid #CBD5E1; "
        "border-radius:10px; padding:0px 12px; font-size:13px; }"
        "QLineEdit:focus { background:#FFFFFF; border:1.5px solid #2563EB; }");

    oldPwdInput_ = new QLineEdit(pwdCard);
    oldPwdInput_->setPlaceholderText(QStringLiteral("输入当前原口令"));
    oldPwdInput_->setFixedHeight(38);
    ThemeManager::instance().setSheet(oldPwdInput_, inputQss);
    attachPasswordVisibilityToggle(oldPwdInput_);

    newPwdInput_ = new QLineEdit(pwdCard);
    newPwdInput_->setPlaceholderText(QStringLiteral("输入新口令（至少 6 位，建议字母+数字）"));
    newPwdInput_->setFixedHeight(38);
    ThemeManager::instance().setSheet(newPwdInput_, inputQss);
    attachPasswordVisibilityToggle(newPwdInput_);

    pwdStrengthBar_ = new PasswordStrengthBar(pwdCard);
    connect(newPwdInput_, &QLineEdit::textChanged, pwdStrengthBar_, &PasswordStrengthBar::evaluate);

    confirmPwdInput_ = new QLineEdit(pwdCard);
    confirmPwdInput_->setPlaceholderText(QStringLiteral("再次确认新口令"));
    confirmPwdInput_->setFixedHeight(38);
    ThemeManager::instance().setSheet(confirmPwdInput_, inputQss);
    attachPasswordVisibilityToggle(confirmPwdInput_);
    connect(confirmPwdInput_, &QLineEdit::returnPressed, this, &PersonalCenterPage::onSavePassword);

    pl->addWidget(oldPwdInput_);
    pl->addWidget(newPwdInput_);
    pl->addWidget(pwdStrengthBar_);
    pl->addWidget(confirmPwdInput_);

    auto* footRow = new QHBoxLayout();
    footRow->setSpacing(10);
    savePwdBtn_ = new QPushButton(QStringLiteral("保存并更新口令"), pwdCard);
    savePwdBtn_->setCursor(Qt::PointingHandCursor);
    savePwdBtn_->setFixedHeight(36);
    ThemeManager::instance().markDarkScope(savePwdBtn_);
    savePwdBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:#2563EB; color:#FFFFFF; border:none; "
        "border-radius:18px; min-height:34px; max-height:36px; padding:0px 20px; "
        "font-size:12.5px; font-weight:800; }"
        "QPushButton:hover { background:#1D4ED8; }"));
    connect(savePwdBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onSavePassword);

    pwdStatus_ = new QLabel(pwdCard);
    pwdStatus_->setWordWrap(true);
    pwdStatus_->hide();
    footRow->addWidget(savePwdBtn_);
    footRow->addWidget(pwdStatus_, 1);
    pl->addLayout(footRow);
    pl->addStretch(1);

    row->addWidget(pwdCard, 3);

    // 右侧：账号安全概览 + 免登录快捷开关
    auto* infoCard = makeSurfaceCard(page);
    auto* il = new QVBoxLayout(infoCard);
    il->setContentsMargins(20, 18, 20, 18);
    il->setSpacing(11);

    il->addWidget(makeCardTitle(QStringLiteral("账号与设备安全"), infoCard));

    auto makeInfoRow = [&](const QString& key, QLabel** outVal) {
        auto* r = new QFrame(infoCard);
        ThemeManager::instance().setSheet(
            r, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                              "border-radius:10px; }"));
        auto* rl = new QHBoxLayout(r);
        rl->setContentsMargins(12, 9, 12, 9);
        auto* k = new QLabel(key, r);
        ThemeManager::instance().setSheet(
            k, QStringLiteral("QLabel { color:#64748B; font-size:12px; font-weight:600; "
                              "background:transparent; border:none; }"));
        auto* v = new QLabel(QStringLiteral("—"), r);
        ThemeManager::instance().setSheet(
            v, QStringLiteral("QLabel { color:#0F172A; font-size:12.5px; font-weight:700; "
                              "background:transparent; border:none; }"));
        rl->addWidget(k);
        rl->addStretch(1);
        rl->addWidget(v);
        *outVal = v;
        return r;
    };

    il->addWidget(makeInfoRow(QStringLiteral("当前账号"), &secAccountName_));
    il->addWidget(makeInfoRow(QStringLiteral("用户 UID"), &secAccountUid_));
    il->addWidget(makeInfoRow(QStringLiteral("身份权限"), &secAccountRole_));
    il->addWidget(makeInfoRow(QStringLiteral("数据托管"), &secDataMode_));

    secRememberSwitch_ = new motion::ToggleSwitch(
        QStringLiteral("在本机记住当前账号（下次启动自动登录）"), infoCard);
    secRememberSwitch_->setCursor(Qt::PointingHandCursor);
    connect(secRememberSwitch_, &QCheckBox::toggled, this, &PersonalCenterPage::onToggleRemember);
    il->addWidget(secRememberSwitch_);

    auto* goSettingsBtn = new QPushButton(QStringLiteral("前往完整偏好设置（主题 / 缩放 / 数据目录）→"),
                                          infoCard);
    goSettingsBtn->setCursor(Qt::PointingHandCursor);
    goSettingsBtn->setFixedHeight(36);
    ThemeManager::instance().setSheet(
        goSettingsBtn, QStringLiteral(
                           "QPushButton { background:#F1F5F9; color:#334155; "
                           "border:1px solid #E2E8F0; border-radius:10px; "
                           "min-height:34px; max-height:36px; padding:0px 14px; "
                           "font-size:12px; font-weight:700; }"
                           "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"));
    connect(goSettingsBtn, &QPushButton::clicked, this, &PersonalCenterPage::showSettingsPage);
    il->addWidget(goSettingsBtn);
    il->addStretch(1);

    row->addWidget(infoCard, 2);
    return page;
}

// ---------------------------------------------------------------------------
// 3. 现代双栏偏好设置页（可视化主题预览卡 + 分段缩放/开屏 + 快捷键 + 数据目录）
// ---------------------------------------------------------------------------
QWidget* PersonalCenterPage::buildSettingsPage() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    ThemeManager::instance().setSheet(
        scroll, QStringLiteral("QScrollArea { background:transparent; border:none; }"));

    auto* container = new QWidget(scroll);
    ThemeManager::instance().setSheet(
        container, QStringLiteral("QWidget { background:transparent; }"));
    auto* root = new QVBoxLayout(container);
    root->setContentsMargins(20, 14, 20, 20);
    root->setSpacing(14);

    // 顶栏：返回 + 标题 + 数据源徽章 + 恢复默认
    auto* headCard = makeSurfaceCard(container);
    auto* head = new QHBoxLayout(headCard);
    head->setContentsMargins(16, 12, 16, 12);
    head->setSpacing(12);

    backBtn_ = new QPushButton(QStringLiteral("返回个人中心"), headCard);
    backBtn_->setCursor(Qt::PointingHandCursor);
    backBtn_->setFixedHeight(34);
    backBtn_->setIconSize(QSize(14, 14));
    ThemeManager::instance().setSheet(
        backBtn_, QStringLiteral(
                      "QPushButton { background:#F1F5F9; color:#334155; border:1px solid #E2E8F0; "
                      "border-radius:17px; min-height:32px; max-height:34px; padding:0px 14px; "
                      "font-size:12px; font-weight:700; }"
                      "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"));
    connect(backBtn_, &QPushButton::clicked, this, [this]() {
        if (stack_ == nullptr) return;
        const bool loggedIn = session_ != nullptr && session_->isLoggedIn();
        motion::switchStack(stack_, loggedIn ? loggedInPage_ : loggedOutPage_,
                            motion::Axis::Horizontal);
    });

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto* title = new QLabel(QStringLiteral("偏好设置"), headCard);
    ThemeManager::instance().setSheet(
        title, QStringLiteral("QLabel { color:#0F172A; font-size:18px; font-weight:800; "
                              "background:transparent; border:none; }"));
    titleCol->addWidget(title);
    titleCol->addWidget(
        makeSubHint(QStringLiteral("本机外观与启动偏好随当前设备保存，切换账号不会被覆盖"), headCard));

    modeBadge_ = new QLabel(headCard);
    modeBadge_->setAlignment(Qt::AlignCenter);

    auto* resetAllBtn = new QPushButton(QStringLiteral("恢复默认"), headCard);
    resetAllBtn->setCursor(Qt::PointingHandCursor);
    resetAllBtn->setFixedHeight(32);
    ThemeManager::instance().setSheet(
        resetAllBtn, QStringLiteral(
                         "QPushButton { background:#FFF1F2; color:#E11D48; border:1px solid #FECDD3; "
                         "border-radius:16px; min-height:30px; max-height:32px; padding:0px 14px; "
                         "font-size:12px; font-weight:700; }"
                         "QPushButton:hover { background:#FFE4E6; }"));
    connect(resetAllBtn, &QPushButton::clicked, this, &PersonalCenterPage::onResetSettings);

    head->addWidget(backBtn_);
    head->addLayout(titleCol, 1);
    head->addWidget(modeBadge_);
    head->addWidget(resetAllBtn);
    root->addWidget(headCard);

    // 主体 2 列卡片网格
    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(14);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);

    const QString segBtnQss = QStringLiteral(
        "QPushButton { background:#F1F5F9; color:#475569; border:1px solid #E2E8F0; "
        "border-radius:10px; min-height:30px; max-height:32px; padding:0px 12px; "
        "font-size:12px; font-weight:700; }"
        "QPushButton:hover { background:#E2E8F0; color:#0F172A; }"
        "QPushButton:checked { background:#EFF6FF; color:#1D4ED8; border:1.5px solid #3B82F6; }");

    // ---- Card 1: 外观与主题 ----
    auto* appearCard = makeSurfaceCard(container);
    auto* al = new QVBoxLayout(appearCard);
    al->setContentsMargins(18, 16, 18, 16);
    al->setSpacing(11);
    al->addWidget(makeCardTitle(QStringLiteral("外观与交互"), appearCard));

    auto* themeCardsRow = new QHBoxLayout();
    themeCardsRow->setSpacing(10);
    themeLightCard_ = new ThemeChoiceCard(ThemeChoiceCard::PreviewKind::Light,
                                          QStringLiteral("浅色模式"),
                                          QStringLiteral("明亮通透日间"), appearCard);
    themeDarkCard_ = new ThemeChoiceCard(ThemeChoiceCard::PreviewKind::Dark,
                                         QStringLiteral("深色模式"),
                                         QStringLiteral("护眼静谧夜间"), appearCard);
    themeSystemCard_ = new ThemeChoiceCard(ThemeChoiceCard::PreviewKind::System,
                                           QStringLiteral("跟随系统"),
                                           QStringLiteral("自动适配系统"), appearCard);
    connect(themeLightCard_, &ThemeChoiceCard::clicked, this,
            [this]() { onSelectThemeMode(AppSettings::ThemeMode::kLight); });
    connect(themeDarkCard_, &ThemeChoiceCard::clicked, this,
            [this]() { onSelectThemeMode(AppSettings::ThemeMode::kDark); });
    connect(themeSystemCard_, &ThemeChoiceCard::clicked, this,
            [this]() { onSelectThemeMode(AppSettings::ThemeMode::kSystem); });
    themeCardsRow->addWidget(themeLightCard_, 1);
    themeCardsRow->addWidget(themeDarkCard_, 1);
    themeCardsRow->addWidget(themeSystemCard_, 1);
    al->addLayout(themeCardsRow);

    themeHint_ = makeSubHint(QString(), appearCard);
    al->addWidget(themeHint_);

    motionCheck_ = new motion::ToggleSwitch(
        QStringLiteral("启用界面微动效（平滑切换、胶囊光晕与轻提示）"), appearCard);
    connect(motionCheck_, &QCheckBox::toggled, this, [this](bool on) {
        AppSettings::setMotionEnabled(on);
        motion::setEnabled(on);
        motion::showToast(this, on ? QStringLiteral("已开启界面平滑动效")
                                   : QStringLiteral("已关闭过渡动效（简洁直达模式）"),
                          motion::ToastTone::Info);
    });
    al->addWidget(motionCheck_);

    auto* scaleTitle = new QLabel(QStringLiteral("界面等比缩放（重启生效）"), appearCard);
    ThemeManager::instance().setSheet(
        scaleTitle, QStringLiteral("QLabel { color:#334155; font-size:12.5px; font-weight:700; "
                                   "background:transparent; border:none; }"));
    al->addWidget(scaleTitle);

    auto* scaleRow = new QHBoxLayout();
    scaleRow->setSpacing(8);
    auto makeScaleBtn = [&](const QString& txt, AppSettings::UiScale sc) {
        auto* b = new QPushButton(txt, appearCard);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(scaleFitsReason(AppSettings::uiScaleFactor(sc)));
        ThemeManager::instance().setSheet(b, segBtnQss);
        connect(b, &QPushButton::clicked, this, [this, sc]() { onSelectUiScale(sc); });
        return b;
    };
    scaleCompactBtn_ = makeScaleBtn(QStringLiteral("90% 紧凑"), AppSettings::UiScale::kCompact);
    scaleNormalBtn_ = makeScaleBtn(QStringLiteral("100% 标准"), AppSettings::UiScale::kNormal);
    scaleComfortBtn_ = makeScaleBtn(QStringLiteral("110% 舒适"), AppSettings::UiScale::kComfort);
    restartAppBtn_ = new QPushButton(QStringLiteral("立即重启生效"), appearCard);
    restartAppBtn_->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().markDarkScope(restartAppBtn_);
    restartAppBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:#2563EB; color:#FFFFFF; border:none; "
        "border-radius:10px; min-height:30px; max-height:32px; padding:0px 12px; "
        "font-size:12px; font-weight:700; }"
        "QPushButton:hover { background:#1D4ED8; }"));
    connect(restartAppBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onRestartApp);

    scaleRow->addWidget(scaleCompactBtn_, 1);
    scaleRow->addWidget(scaleNormalBtn_, 1);
    scaleRow->addWidget(scaleComfortBtn_, 1);
    scaleRow->addWidget(restartAppBtn_);
    al->addLayout(scaleRow);

    uiScaleHint_ = makeSubHint(QString(), appearCard);
    al->addWidget(uiScaleHint_);
    al->addStretch(1);
    grid->addWidget(appearCard, 0, 0);

    // ---- Card 2: 启动体验与自动登录 ----
    auto* bootCard = makeSurfaceCard(container);
    auto* bl = new QVBoxLayout(bootCard);
    bl->setContentsMargins(18, 16, 18, 16);
    bl->setSpacing(11);
    bl->addWidget(makeCardTitle(QStringLiteral("启动与登录体验"), bootCard));

    auto* splashCap = new QLabel(QStringLiteral("开屏智算路网动画策略"), bootCard);
    ThemeManager::instance().setSheet(
        splashCap, QStringLiteral("QLabel { color:#334155; font-size:12.5px; font-weight:700; "
                                  "background:transparent; border:none; }"));
    bl->addWidget(splashCap);

    auto* splashRow = new QHBoxLayout();
    splashRow->setSpacing(8);
    auto makeSplashBtn = [&](const QString& txt, AppSettings::SplashMode m) {
        auto* b = new QPushButton(txt, bootCard);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        ThemeManager::instance().setSheet(b, segBtnQss);
        connect(b, &QPushButton::clicked, this, [this, m]() { onSelectSplashMode(m); });
        return b;
    };
    splashFirstBtn_ = makeSplashBtn(QStringLiteral("仅首次启动"), AppSettings::SplashMode::kFirstRun);
    splashAlwaysBtn_ = makeSplashBtn(QStringLiteral("每次启动"), AppSettings::SplashMode::kAlways);
    splashNeverBtn_ = makeSplashBtn(QStringLiteral("不播放"), AppSettings::SplashMode::kNever);
    splashRow->addWidget(splashFirstBtn_, 1);
    splashRow->addWidget(splashAlwaysBtn_, 1);
    splashRow->addWidget(splashNeverBtn_, 1);
    bl->addLayout(splashRow);

    splashHint_ = makeSubHint(QString(), bootCard);
    bl->addWidget(splashHint_);

    auto* splashActRow = new QHBoxLayout();
    splashActRow->setSpacing(8);
    previewSplashBtn_ = new QPushButton(QStringLiteral("预览一次开屏"), bootCard);
    previewSplashBtn_->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().setSheet(previewSplashBtn_, segBtnQss);
    connect(previewSplashBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onPreviewSplash);

    auto* resetFirstBtn = new QPushButton(QStringLiteral("重置首次标记"), bootCard);
    resetFirstBtn->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().setSheet(resetFirstBtn, segBtnQss);
    connect(resetFirstBtn, &QPushButton::clicked, this,
            &PersonalCenterPage::onResetSplashFirstRun);
    splashActRow->addWidget(previewSplashBtn_);
    splashActRow->addWidget(resetFirstBtn);
    splashActRow->addStretch(1);
    bl->addLayout(splashActRow);

    auto* sep2 = new QFrame(bootCard);
    sep2->setFrameShape(QFrame::HLine);
    ThemeManager::instance().setSheet(sep2, QStringLiteral("QFrame { color:#E2E8F0; }"));
    bl->addWidget(sep2);

    rememberCheck_ = new motion::ToggleSwitch(
        QStringLiteral("在这台设备上记住登录状态（下次自动登录）"), bootCard);
    rememberCheck_->setCursor(Qt::PointingHandCursor);
    connect(rememberCheck_, &QCheckBox::toggled, this, &PersonalCenterPage::onToggleRemember);
    bl->addWidget(rememberCheck_);

    rememberHint_ = makeSubHint(QString(), bootCard);
    bl->addWidget(rememberHint_);

    clearRememberBtn_ = new QPushButton(QStringLiteral("清除本机免登录令牌"), bootCard);
    clearRememberBtn_->setCursor(Qt::PointingHandCursor);
    ThemeManager::instance().setSheet(
        clearRememberBtn_, QStringLiteral(
                               "QPushButton { background:#F8FAFC; color:#DC2626; "
                               "border:1px solid #E2E8F0; border-radius:10px; "
                               "min-height:30px; max-height:32px; padding:0px 13px; "
                               "font-size:12px; font-weight:700; }"
                               "QPushButton:hover { background:#FFF1F2; border-color:#FECDD3; }"
                               "QPushButton:disabled { color:#94A3B8; background:#F1F5F9; }"));
    connect(clearRememberBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onClearRemembered);
    bl->addWidget(clearRememberBtn_, 0, Qt::AlignLeft);
    bl->addStretch(1);
    grid->addWidget(bootCard, 0, 1);

    // ---- Card 3: 快捷键速查 ----
    auto* keyCard = makeSurfaceCard(container);
    auto* kl = new QVBoxLayout(keyCard);
    kl->setContentsMargins(18, 16, 18, 16);
    kl->setSpacing(10);
    kl->addWidget(makeCardTitle(QStringLiteral("快捷键速查"), keyCard));

    auto* keyGrid = new QGridLayout();
    keyGrid->setHorizontalSpacing(12);
    keyGrid->setVerticalSpacing(8);
    struct KeyHint {
        const char* keys;
        const char* what;
    };
    const KeyHint kHints[] = {
        {"Ctrl + 1 … 7", "切换主功能页面（首页 / 推荐 / 导航 / 日记 / AI / 个人 / 广场）"},
        {"Ctrl + P", "随时打开本偏好设置页（Ctrl + , 亦可）"},
        {"Enter", "登录、注册、AI 对话与私信框快速发送"},
        {"Shift + Enter", "旅友私信输入框内换行"},
        {"Esc / 单击", "立即跳过开屏动画或关闭弹窗"},
    };
    for (int i = 0; i < 5; ++i) {
        auto* kCap = new QLabel(QString::fromUtf8(kHints[i].keys), keyCard);
        kCap->setAlignment(Qt::AlignCenter);
        ThemeManager::instance().setSheet(
            kCap, QStringLiteral(
                      "QLabel { background:#F1F5F9; color:#334155; border:1px solid #CBD5E1; "
                      "border-radius:7px; padding:3px 10px; font-size:11.5px; font-weight:700; }"));
        auto* wLbl = makeSubHint(QString::fromUtf8(kHints[i].what), keyCard);
        keyGrid->addWidget(kCap, i, 0);
        keyGrid->addWidget(wLbl, i, 1);
    }
    keyGrid->setColumnStretch(1, 1);
    kl->addLayout(keyGrid);
    kl->addStretch(1);
    grid->addWidget(keyCard, 1, 0);

    // ---- Card 4: 账户数据位置 ----
    auto* dataCard = makeSurfaceCard(container);
    auto* dl = new QVBoxLayout(dataCard);
    dl->setContentsMargins(18, 16, 18, 16);
    dl->setSpacing(10);
    dl->addWidget(makeCardTitle(QStringLiteral("账户数据与存储位置"), dataCard));

    dataSourceLabel_ = new QLabel(dataCard);
    dataSourceLabel_->setWordWrap(true);
    ThemeManager::instance().setSheet(
        dataSourceLabel_, QStringLiteral("QLabel { color:#1E293B; font-size:12.5px; font-weight:700; "
                                         "background:transparent; border:none; }"));
    dl->addWidget(dataSourceLabel_);

    dataPathLabel_ = new QLabel(dataCard);
    dataPathLabel_->setWordWrap(true);
    dataPathLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ThemeManager::instance().setSheet(
        dataPathLabel_, QStringLiteral(
                            "QLabel { background:#F8FAFC; color:#475569; border:1px solid #E2E8F0; "
                            "border-radius:10px; padding:10px 12px; font-size:11.5px; }"));
    dl->addWidget(dataPathLabel_);

    auto* dataActRow = new QHBoxLayout();
    dataActRow->setSpacing(8);
    openDirBtn_ = new QPushButton(QStringLiteral("打开数据目录"), dataCard);
    openDirBtn_->setCursor(Qt::PointingHandCursor);
    openDirBtn_->setIconSize(QSize(14, 14));
    ThemeManager::instance().setSheet(openDirBtn_, segBtnQss);
    connect(openDirBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onOpenDataDir);

    copyPathBtn_ = new QPushButton(QStringLiteral("复制路径"), dataCard);
    copyPathBtn_->setCursor(Qt::PointingHandCursor);
    copyPathBtn_->setIconSize(QSize(14, 14));
    ThemeManager::instance().setSheet(copyPathBtn_, segBtnQss);
    connect(copyPathBtn_, &QPushButton::clicked, this, &PersonalCenterPage::onCopyDataDir);

    dataActRow->addWidget(openDirBtn_);
    dataActRow->addWidget(copyPathBtn_);
    dataActRow->addStretch(1);
    dl->addLayout(dataActRow);
    dl->addWidget(makeSubHint(
        QStringLiteral("服务器模式下账号、画像与收藏以服务端为准，本地文件仅作离线快照。"), dataCard));
    dl->addStretch(1);
    grid->addWidget(dataCard, 1, 1);

    root->addLayout(grid);
    root->addStretch(1);
    scroll->setWidget(container);
    return scroll;
}

// ---------------------------------------------------------------------------
// 刷新逻辑
// ---------------------------------------------------------------------------
void PersonalCenterPage::syncThemeIcons() {
    const bool dark = ThemeManager::instance().isDark();
    const QColor neutralFg = dark ? QColor("#CBD5E1") : QColor("#334155");
    const QColor accentFg = dark ? QColor("#93C5FD") : QColor("#1D4ED8");

    if (backBtn_) {
        backBtn_->setIcon(QIcon(makeProfileIconPixmap(ProfileIconKind::Back, 14, neutralFg)));
    }
    if (openDirBtn_) {
        openDirBtn_->setIcon(QIcon(makeProfileIconPixmap(ProfileIconKind::Folder, 14, neutralFg)));
    }
    if (copyPathBtn_) {
        copyPathBtn_->setIcon(QIcon(makeProfileIconPixmap(ProfileIconKind::Copy, 14, neutralFg)));
    }
    if (syncActivityBtn_) {
        syncActivityBtn_->setIcon(
            QIcon(makeProfileIconPixmap(ProfileIconKind::Refresh, 13, accentFg)));
    }
}

void PersonalCenterPage::refresh() {
    if (stack_ == nullptr || session_ == nullptr) return;
    const bool loggedIn = session_->isLoggedIn();
    const bool onSettings = (stack_->currentWidget() == settingsPage_);
    if (!onSettings) {
        stack_->setCurrentWidget(loggedIn ? loggedInPage_ : loggedOutPage_);
    }
    refreshSettings();
    if (!loggedIn) return;

    // 首次登录或切换账号时拉一次社区公开资料，补充真实粉丝/关注/游记/评论计数
    if (!hasSocialProfile_ || cachedSocialUid_ != session_->currentUid()) {
        refreshActivityTab(true);
    }
    refreshHeader();
    refreshPersonaTab();
    refreshSpotGrids();
    refreshSecurityTab();
}

void PersonalCenterPage::showSettingsPage() {
    if (stack_ == nullptr || settingsPage_ == nullptr) return;
    motion::switchStack(stack_, settingsPage_, motion::Axis::Horizontal);
    refreshSettings();
}

void PersonalCenterPage::refreshHeader() {
    const ts::UserRecord* me = session_ ? session_->currentUser() : nullptr;
    if (me == nullptr || heroBanner_ == nullptr) return;

    const QString name = toQt(me->name);
    const QString avatarPath = session_->avatarPathFor(me->uid);
    const bool isAdmin = (me->role == ts::UserRole::kAdmin);
    const bool isRemote = session_->isRemoteBacked();
    const int works = hasSocialProfile_
                          ? (cachedSocialProfile_.diaries.size() + cachedSocialProfile_.comments.size())
                          : 0;

    QString meta = QStringLiteral("UID #%1 · 兴趣 %2 · 收藏 %3 · 足迹 %4")
                       .arg(me->uid)
                       .arg(me->interestTags.size())
                       .arg(me->favorites.size())
                       .arg(me->history.size());
    if (hasSocialProfile_) {
        meta += QStringLiteral(" · 粉丝 %1 · 关注 %2")
                    .arg(cachedSocialProfile_.followerCount)
                    .arg(cachedSocialProfile_.followingCount);
    }

    heroBanner_->setUserData(
        makeAvatarPixmap(avatarPath, name, 76, me->uid), !avatarPath.isEmpty(), name, me->uid,
        isAdmin,
        computeExplorerRank(me->interestTags.size(), me->favorites.size(), me->history.size(),
                            works),
        meta, isRemote);

    if (tileTags_) {
        tileTags_->setValue(QString::number(me->interestTags.size()),
                            me->interestTags.size() > 0 ? QStringLiteral("已生效")
                                                        : QStringLiteral("待定制"));
    }
    if (tileFavs_) {
        tileFavs_->setValue(QString::number(me->favorites.size()), QStringLiteral("个景点"));
    }
    if (tileHist_) {
        tileHist_->setValue(QString::number(me->history.size()), QStringLiteral("条记录"));
    }
    if (tileActivity_) {
        if (hasSocialProfile_) {
            tileActivity_->setValue(
                QString::number(works),
                QStringLiteral("条动态 · %1 粉").arg(cachedSocialProfile_.followerCount));
        } else {
            tileActivity_->setValue(QStringLiteral("--"),
                                    isRemote ? QStringLiteral("点击同步")
                                             : QStringLiteral("离线模式"));
        }
    }

    if (tabBar_) {
        tabBar_->setBadgeCount(1, me->favorites.size());
        tabBar_->setBadgeCount(2, me->history.size());
        tabBar_->setBadgeCount(3, works);
    }
}

void PersonalCenterPage::refreshPersonaTab() {
    const ts::UserRecord* me = session_ ? session_->currentUser() : nullptr;
    if (me == nullptr) return;

    QStringList myTags;
    for (int i = 0; i < me->interestTags.size(); ++i) {
        const QString t = toQt(me->interestTags[i]).trimmed();
        if (!t.isEmpty()) myTags.push_back(t);
    }

    // 重建已选标签胶囊区（每行最多 4 枚，左对齐）
    if (activeTagsBox_ && activeTagsBox_->layout()) {
        auto* vbox = qobject_cast<QVBoxLayout*>(activeTagsBox_->layout());
        clearLayoutItems(vbox);
        if (myTags.isEmpty()) {
            auto* emptyCard = new QFrame(activeTagsBox_);
            ThemeManager::instance().setSheet(
                emptyCard, QStringLiteral("QFrame { background:#F8FAFC; border:1px dashed #CBD5E1; "
                                          "border-radius:11px; }"));
            auto* el = new QHBoxLayout(emptyCard);
            el->setContentsMargins(14, 12, 14, 12);
            el->addWidget(makeSubHint(
                QStringLiteral("还没有兴趣标签，点击下方热门旅行标签即可一键定制你的专属推荐画像"),
                emptyCard));
            vbox->addWidget(emptyCard);
        } else {
            QHBoxLayout* curRow = nullptr;
            int col = 0;
            for (const QString& tag : myTags) {
                if (!curRow || col >= 4) {
                    if (curRow) curRow->addStretch(1);
                    curRow = new QHBoxLayout();
                    curRow->setContentsMargins(0, 0, 0, 0);
                    curRow->setSpacing(7);
                    vbox->addLayout(curRow);
                    col = 0;
                }
                auto* chip = new QFrame(activeTagsBox_);
                ThemeManager::instance().setSheet(
                    chip, QStringLiteral("QFrame { background:#EFF6FF; border:1px solid #93C5FD; "
                                         "border-radius:14px; }"));
                auto* cl = new QHBoxLayout(chip);
                cl->setContentsMargins(10, 4, 6, 4);
                cl->setSpacing(5);
                auto* lbl = new QLabel(QStringLiteral("# %1").arg(tag), chip);
                ThemeManager::instance().setSheet(
                    lbl, QStringLiteral("QLabel { color:#1D4ED8; font-size:12px; font-weight:700; "
                                        "background:transparent; border:none; }"));
                auto* rm = new QPushButton(chip);
                rm->setCursor(Qt::PointingHandCursor);
                rm->setFixedSize(18, 18);
                rm->setToolTip(QStringLiteral("移除「%1」").arg(tag));
                rm->setIcon(QIcon(makeProfileIconPixmap(
                    ProfileIconKind::Close, 10,
                    ThemeManager::instance().isDark() ? QColor("#93C5FD") : QColor("#2563EB"))));
                rm->setIconSize(QSize(10, 10));
                ThemeManager::instance().setSheet(
                    rm, QStringLiteral(
                            "QPushButton { background:transparent; border:none; border-radius:9px; "
                            "padding:0px; }"
                            "QPushButton:hover { background:#DBEAFE; }"));
                connect(rm, &QPushButton::clicked, this, [this, tag]() { onRemoveTag(tag); });
                cl->addWidget(lbl);
                cl->addWidget(rm);
                curRow->addWidget(chip);
                ++col;
            }
            if (curRow) curRow->addStretch(1);
        }
    }

    // 重建热门旅行标签一键点选池（4 列等宽满铺网格，兼顾精致胶囊感与横向空间利用率）
    if (presetTagsBox_ && presetTagsBox_->layout()) {
        auto* grid = qobject_cast<QGridLayout*>(presetTagsBox_->layout());
        clearLayoutItems(grid);
        const QStringList& presets = presetTravelTags();
        for (int i = 0; i < presets.size(); ++i) {
            const QString& tag = presets[i];
            const bool picked = myTags.contains(tag);
            auto* btn = new QPushButton(
                picked ? QStringLiteral("✓ %1").arg(tag) : QStringLiteral("+ %1").arg(tag),
                presetTagsBox_);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setFixedHeight(32);
            ThemeManager::instance().setSheet(
                btn,
                picked
                    ? QStringLiteral(
                          "QPushButton { background:#ECFDF5; color:#047857; "
                          "border:1px solid #6EE7B7; border-radius:16px; "
                          "min-height:30px; max-height:32px; padding:0px 10px; "
                          "font-size:12px; font-weight:700; }"
                          "QPushButton:hover { background:#D1FAE5; }")
                    : QStringLiteral(
                          "QPushButton { background:#F8FAFC; color:#475569; "
                          "border:1px solid #E2E8F0; border-radius:16px; "
                          "min-height:30px; max-height:32px; padding:0px 10px; "
                          "font-size:12px; font-weight:600; }"
                          "QPushButton:hover { background:#EFF6FF; color:#1D4ED8; "
                          "border-color:#93C5FD; }"));
            connect(btn, &QPushButton::clicked, this, [this, tag]() { onTogglePresetTag(tag); });
            grid->addWidget(btn, i / 4, i % 4);
        }
    }

    if (personaQuotaLabel_) {
        const QString statusNote =
            myTags.isEmpty()
                ? QStringLiteral("挑选 2~5 个偏好标签，可显著提升景点推荐与 AI 行程精准度")
                : QStringLiteral("已选 %1 / 12 个标签 · 推荐排序与 AI 行程规划已实时生效")
                      .arg(myTags.size());
        personaQuotaLabel_->setText(statusNote);
    }
    if (clearTagsBtn_) {
        clearTagsBtn_->setVisible(!myTags.isEmpty());
    }

    // 重建近期足迹速览（最多展示前 4 条）
    if (recentHistPreviewLayout_) {
        clearLayoutItems(recentHistPreviewLayout_);
        if (me->history.size() == 0) {
            recentHistPreviewLayout_->addWidget(makeSubHint(
                QStringLiteral("暂无浏览足迹，去「景点推荐」探索感兴趣的目的地吧")));
        } else {
            const int showCount = std::min<int>(me->history.size(), 4);
            for (int i = 0; i < showCount; ++i) {
                const int uid = me->history[i];
                QString name = QStringLiteral("景点 #%1").arg(uid);
                QString sub;
                if (catalog_ != nullptr) {
                    if (const auto* poi = catalog_->byUid(uid)) {
                        name = toQt(poi->name);
                        sub = toQt(poi->region);
                        if (!poi->category.empty()) {
                            sub += (sub.isEmpty() ? QString() : QStringLiteral(" · ")) +
                                   toQt(poi->category);
                        }
                    }
                }
                auto* item = new QFrame(this);
                ThemeManager::instance().setSheet(
                    item, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                         "border-radius:10px; }"));
                auto* il = new QHBoxLayout(item);
                il->setContentsMargins(11, 7, 10, 7);
                il->setSpacing(8);

                auto* badge = new QLabel(QStringLiteral("#%1").arg(i + 1), item);
                ThemeManager::instance().setSheet(
                    badge, QStringLiteral("QLabel { background:#ECFDF5; color:#047857; "
                                          "border-radius:8px; padding:1px 6px; font-size:10.5px; "
                                          "font-weight:800; }"));
                auto* textCol = new QVBoxLayout();
                textCol->setSpacing(1);
                auto* nl = new ElidedLabel(name, item);
                ThemeManager::instance().setSheet(
                    nl, QStringLiteral("QLabel { color:#0F172A; font-size:12.5px; font-weight:700; "
                                       "background:transparent; border:none; }"));
                textCol->addWidget(nl);
                if (!sub.isEmpty()) {
                    auto* sl = new ElidedLabel(sub, item);
                    ThemeManager::instance().setSheet(
                        sl, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                                           "background:transparent; border:none; }"));
                    textCol->addWidget(sl);
                }

                auto* goBtn = new QPushButton(QStringLiteral("查看"), item);
                goBtn->setCursor(Qt::PointingHandCursor);
                goBtn->setFixedHeight(24);
                ThemeManager::instance().setSheet(
                    goBtn, QStringLiteral(
                               "QPushButton { background:#EFF6FF; color:#1D4ED8; "
                               "border:1px solid #BFDBFE; border-radius:12px; "
                               "min-height:22px; max-height:24px; padding:0px 10px; "
                               "font-size:11px; font-weight:700; }"
                               "QPushButton:hover { background:#DBEAFE; }"));
                connect(goBtn, &QPushButton::clicked, this,
                        [this, name]() { emit openSpotRequested(name); });

                il->addWidget(badge);
                il->addLayout(textCol, 1);
                il->addWidget(goBtn);
                recentHistPreviewLayout_->addWidget(item);
            }
        }
        recentHistPreviewLayout_->addStretch(1);
    }

    // 社区名片统计同步
    if (hasSocialProfile_) {
        if (socialFollowerVal_)
            socialFollowerVal_->setText(QString::number(cachedSocialProfile_.followerCount));
        if (socialFollowingVal_)
            socialFollowingVal_->setText(QString::number(cachedSocialProfile_.followingCount));
        if (socialDiariesVal_)
            socialDiariesVal_->setText(QString::number(cachedSocialProfile_.diaries.size()));
        if (socialCommentsVal_)
            socialCommentsVal_->setText(QString::number(cachedSocialProfile_.comments.size()));
        if (socialSyncNote_) {
            socialSyncNote_->setText(QStringLiteral("已与旅友广场云端账号数据实时同步"));
        }
    } else {
        for (QLabel* lbl : {socialFollowerVal_, socialFollowingVal_, socialDiariesVal_, socialCommentsVal_}) {
            if (lbl) lbl->setText(QStringLiteral("--"));
        }
        if (socialSyncNote_) {
            socialSyncNote_->setText(
                (session_ && session_->isRemoteBacked())
                    ? QStringLiteral("点击「我的动态 →」拉取最新社区互动数据")
                    : QStringLiteral("当前处于本机离线模式，接入服务器后展示社区社交数据"));
        }
    }
}

void PersonalCenterPage::refreshSpotGrids() {
    const ts::UserRecord* me = session_ ? session_->currentUser() : nullptr;
    if (me == nullptr) return;

    auto isFavUid = [&](int uid) {
        for (int i = 0; i < me->favorites.size(); ++i) {
            if (me->favorites[i] == uid) return true;
        }
        return false;
    };

    auto buildCardData = [&](int uid, int orderNum) {
        SpotRecordCard::Data d;
        d.poiUid = uid;
        d.orderNum = orderNum;
        d.name = QStringLiteral("景点 #%1").arg(uid);
        d.isFavorite = isFavUid(uid);
        if (catalog_ != nullptr) {
            if (const auto* poi = catalog_->byUid(uid)) {
                d.name = toQt(poi->name);
                d.region = toQt(poi->region);
                d.category = toQt(poi->category);
                d.rating = poi->rating;
                const QString rawTags = toQt(poi->tags);
                if (!rawTags.isEmpty()) {
                    d.tags = rawTags.split(QLatin1Char(';'), Qt::SkipEmptyParts);
                }
            }
        }
        return d;
    };

    auto populateGrid = [&](QGridLayout* grid, const ts::ArrayList<int>& uids,
                            const QString& query, QLabel* summaryLbl, bool isHistory) {
        if (!grid) return;
        clearLayoutItems(grid);
        const QString kw = query.trimmed();

        QVector<SpotRecordCard::Data> items;
        for (int i = 0; i < uids.size(); ++i) {
            auto d = buildCardData(uids[i], isHistory ? (i + 1) : 0);
            if (!kw.isEmpty()) {
                const bool match = d.name.contains(kw, Qt::CaseInsensitive) ||
                                   d.region.contains(kw, Qt::CaseInsensitive) ||
                                   d.category.contains(kw, Qt::CaseInsensitive) ||
                                   d.tags.join(QLatin1Char(' ')).contains(kw, Qt::CaseInsensitive);
                if (!match) continue;
            }
            items.push_back(d);
        }

        if (summaryLbl) {
            summaryLbl->setText(
                isHistory
                    ? QStringLiteral("共 %1 条足迹（最多保留 20 条 · 支持一键收藏）").arg(uids.size())
                    : QStringLiteral("共收藏 %1 个景点").arg(uids.size()));
        }

        if (items.isEmpty()) {
            auto* empty = makeSurfaceCard(grid->parentWidget());
            auto* el = new QVBoxLayout(empty);
            el->setContentsMargins(24, 42, 24, 42);
            el->setSpacing(10);
            auto* icon = new QLabel(empty);
            icon->setAlignment(Qt::AlignCenter);
            icon->setPixmap(makeProfileIconPixmap(
                isHistory ? ProfileIconKind::Footprint : ProfileIconKind::HeartOutline, 42,
                QColor("#94A3B8")));
            auto* txt = new QLabel(
                uids.size() == 0
                    ? (isHistory ? QStringLiteral("还没有浏览足迹，打开任意景点详情会自动记录")
                                 : QStringLiteral("还没有收藏景点，可在「浏览足迹」或「景点推荐」中一键收藏"))
                    : QStringLiteral("没有匹配「%1」的景点记录").arg(kw),
                empty);
            txt->setAlignment(Qt::AlignCenter);
            ThemeManager::instance().setSheet(
                txt, QStringLiteral("QLabel { color:#64748B; font-size:13px; font-weight:600; "
                                    "background:transparent; border:none; }"));
            el->addWidget(icon);
            el->addWidget(txt);
            if (!isHistory && uids.size() == 0 && me->history.size() > 0) {
                auto* jumpHist = new QPushButton(QStringLiteral("去浏览足迹挑选收藏 →"), empty);
                jumpHist->setCursor(Qt::PointingHandCursor);
                jumpHist->setFixedHeight(32);
                ThemeManager::instance().setSheet(
                    jumpHist, QStringLiteral(
                                  "QPushButton { background:#EFF6FF; color:#1D4ED8; "
                                  "border:1px solid #BFDBFE; border-radius:16px; "
                                  "min-height:30px; max-height:32px; padding:0px 16px; "
                                  "font-size:12px; font-weight:700; }"
                                  "QPushButton:hover { background:#DBEAFE; }"));
                connect(jumpHist, &QPushButton::clicked, this,
                        [this]() { tabBar_->setCurrentIndex(2); });
                el->addWidget(jumpHist, 0, Qt::AlignCenter);
            }
            grid->addWidget(empty, 0, 0, 1, 2);
            return;
        }

        for (int i = 0; i < items.size(); ++i) {
            auto* card = new SpotRecordCard(items[i], grid->parentWidget());
            connect(card, &SpotRecordCard::openSpotClicked, this,
                    &PersonalCenterPage::openSpotRequested);
            connect(card, &SpotRecordCard::toggleFavoriteClicked, this,
                    &PersonalCenterPage::onToggleSpotFavorite);
            grid->addWidget(card, i / 2, i % 2);
        }
    };

    populateGrid(favGrid_, me->favorites, favSearchInput_ ? favSearchInput_->text() : QString(),
                 favSummaryLabel_, false);
    populateGrid(histGrid_, me->history, histSearchInput_ ? histSearchInput_->text() : QString(),
                 histSummaryLabel_, true);
}

void PersonalCenterPage::refreshActivityTab(bool forceFetch) {
    if (session_ == nullptr || !session_->isLoggedIn()) return;

    if (forceFetch && session_->isRemoteBacked() && session_->remoteStore() != nullptr) {
        travel::net::CommunityUserProfile prof;
        QString err;
        if (session_->remoteStore()->fetchCommunityUserProfile(session_->currentUid(), &prof, &err)) {
            cachedSocialProfile_ = prof;
            cachedSocialUid_ = session_->currentUid();
            hasSocialProfile_ = true;
        }
    }

    if (actDiariesLayout_) clearLayoutItems(actDiariesLayout_);
    if (actCommentsLayout_) clearLayoutItems(actCommentsLayout_);

    auto addDiaryCard = [this](const travel::net::AdminUserDiaryItem& d) {
        auto* card = new QFrame(this);
        ThemeManager::instance().setSheet(
            card, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                 "border-radius:11px; }"));
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(12, 10, 12, 10);
        cl->setSpacing(6);

        auto* topRow = new QHBoxLayout();
        topRow->setSpacing(8);
        auto* tl = new ElidedLabel(d.title, card);
        ThemeManager::instance().setSheet(
            tl, QStringLiteral("QLabel { color:#0F172A; font-size:13px; font-weight:700; "
                               "background:transparent; border:none; }"));
        topRow->addWidget(tl, 1);

        auto* viewBtn = new QPushButton(QStringLiteral("查看"), card);
        viewBtn->setCursor(Qt::PointingHandCursor);
        ThemeManager::instance().setSheet(
            viewBtn,
            QStringLiteral("QPushButton { background:#EFF6FF; color:#1D4ED8; border:1px solid #BFDBFE; "
                           "border-radius:8px; padding:2px 9px; font-size:11px; font-weight:700; }"
                           "QPushButton:hover { background:#DBEAFE; }"));
        const int diaryId = d.id;
        const QString diaryTitle = d.title;
        connect(viewBtn, &QPushButton::clicked, this, [this, diaryId]() {
            emit openDiaryRequested(diaryId);
        });

        auto* delBtn = new QPushButton(QStringLiteral("删除"), card);
        delBtn->setCursor(Qt::PointingHandCursor);
        delBtn->setToolTip(QStringLiteral("删除我发布的这篇游记"));
        ThemeManager::instance().setSheet(
            delBtn,
            QStringLiteral("QPushButton { background:#FEF2F2; color:#B91C1C; border:1px solid #FECACA; "
                           "border-radius:8px; padding:2px 9px; font-size:11px; font-weight:700; }"
                           "QPushButton:hover { background:#FEE2E2; }"));
        connect(delBtn, &QPushButton::clicked, this, [this, diaryId, diaryTitle]() {
            onDeleteMyDiary(diaryId, diaryTitle);
        });
        topRow->addWidget(viewBtn);
        topRow->addWidget(delBtn);
        cl->addLayout(topRow);

        auto* ml = new QLabel(QStringLiteral("%1 · 热度 %2 · ★ %3")
                                  .arg(d.destination)
                                  .arg(d.views)
                                  .arg(d.avgRating, 0, 'f', 1),
                              card);
        ThemeManager::instance().setSheet(
            ml, QStringLiteral("QLabel { color:#64748B; font-size:11.5px; "
                               "background:transparent; border:none; }"));
        cl->addWidget(ml);
        actDiariesLayout_->addWidget(card);
    };

    if (!hasSocialProfile_) {
        if (!session_->isRemoteBacked() && localDiaryListFn_) {
            const ts::UserRecord* me = session_->currentUser();
            const QVector<travel::net::AdminUserDiaryItem> localDiaries =
                me ? localDiaryListFn_(me->uid, toQt(me->name))
                   : QVector<travel::net::AdminUserDiaryItem>{};
            if (actSummaryLabel_) {
                actSummaryLabel_->setText(
                    QStringLiteral("本机离线模式 · 你已发布 %1 篇本地游记（可在此直接管理与删除）")
                        .arg(localDiaries.size()));
            }
            if (actDiariesLayout_) {
                if (localDiaries.isEmpty()) {
                    actDiariesLayout_->addWidget(
                        makeSubHint(QStringLiteral("你还没有发布旅行游记，去「旅游日记与 AIGC」记录精彩旅程吧")));
                } else {
                    for (const auto& d : localDiaries) addDiaryCard(d);
                }
                actDiariesLayout_->addStretch(1);
            }
            if (actCommentsLayout_) {
                actCommentsLayout_->addWidget(
                    makeSubHint(QStringLiteral("当前为本机离线模式，接入服务器后可同步云端社区评论")));
                actCommentsLayout_->addStretch(1);
            }
            return;
        }
        if (actSummaryLabel_) {
            actSummaryLabel_->setText(
                session_->isRemoteBacked()
                    ? QStringLiteral("暂未拉取到云端动态，点击右侧「刷新动态」重试")
                    : QStringLiteral("当前为本机离线模式，接入服务器后可查看你在社区发布的游记与评论"));
        }
        if (actDiariesLayout_) {
            actDiariesLayout_->addWidget(makeSubHint(QStringLiteral("暂无可展示的云端游记数据")));
        }
        if (actCommentsLayout_) {
            actCommentsLayout_->addWidget(makeSubHint(QStringLiteral("暂无可展示的云端评论数据")));
        }
        return;
    }

    const auto& p = cachedSocialProfile_;
    if (actSummaryLabel_) {
        actSummaryLabel_->setText(
            QStringLiteral("粉丝 %1 · 关注 %2 · 已发布 %3 篇游记 · %4 条社区评论")
                .arg(p.followerCount)
                .arg(p.followingCount)
                .arg(p.diaries.size())
                .arg(p.comments.size()));
    }

    if (actDiariesLayout_) {
        if (p.diaries.isEmpty()) {
            actDiariesLayout_->addWidget(
                makeSubHint(QStringLiteral("你还没有发布旅行游记，去「旅游日记与 AIGC」记录精彩旅程吧")));
        } else {
            for (const auto& d : p.diaries) {
                addDiaryCard(d);
            }
        }
        actDiariesLayout_->addStretch(1);
    }

    if (actCommentsLayout_) {
        if (p.comments.isEmpty()) {
            actCommentsLayout_->addWidget(makeSubHint(QStringLiteral("还没有发布过游记评论")));
        } else {
            for (const auto& c : p.comments) {
                auto* card = new QFrame(this);
                ThemeManager::instance().setSheet(
                    card, QStringLiteral("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; "
                                         "border-radius:11px; }"));
                auto* cl = new QVBoxLayout(card);
                cl->setContentsMargins(12, 10, 12, 10);
                cl->setSpacing(4);
                auto* tl = new ElidedLabel(QStringLiteral("评《%1》").arg(c.diaryTitle), card);
                ThemeManager::instance().setSheet(
                    tl, QStringLiteral("QLabel { color:#2563EB; font-size:12px; font-weight:700; "
                                       "background:transparent; border:none; }"));
                auto* body = new QLabel(c.content, card);
                body->setWordWrap(true);
                ThemeManager::instance().setSheet(
                    body, QStringLiteral("QLabel { color:#1E293B; font-size:12.5px; "
                                         "background:transparent; border:none; }"));
                auto* dt = new QLabel(c.date, card);
                ThemeManager::instance().setSheet(
                    dt, QStringLiteral("QLabel { color:#64748B; font-size:11px; "
                                       "background:transparent; border:none; }"));
                cl->addWidget(tl);
                cl->addWidget(body);
                cl->addWidget(dt);
                actCommentsLayout_->addWidget(card);
            }
        }
        actCommentsLayout_->addStretch(1);
    }

    refreshHeader();
    refreshPersonaTab();
}

void PersonalCenterPage::refreshSecurityTab() {
    const ts::UserRecord* me = session_ ? session_->currentUser() : nullptr;
    if (me == nullptr) return;

    const bool remote = session_->isRemoteBacked();
    if (secAccountName_) secAccountName_->setText(toQt(me->name));
    if (secAccountUid_) secAccountUid_->setText(QStringLiteral("#%1").arg(me->uid));
    if (secAccountRole_) secAccountRole_->setText(QString::fromUtf8(ts::userRoleName(me->role)));
    if (secDataMode_) {
        secDataMode_->setText(remote ? QStringLiteral("云端实时同步") : QStringLiteral("本机离线存储"));
    }
    if (pwdHint_) {
        pwdHint_->setText(
            remote ? QStringLiteral("当前账号由云端服务器托管：改密会立即同步至服务器，旧口令当场失效。")
                   : QStringLiteral("改密后按新盐重算摘要并立即写盘，旧口令当场失效。"));
    }
    if (secRememberSwitch_) {
        const QSignalBlocker blocker(secRememberSwitch_);
        secRememberSwitch_->setChecked(session_->rememberedUid() == session_->currentUid());
    }
}

void PersonalCenterPage::refreshSettings() {
    // 主题预览卡状态
    const auto currentTheme = ThemeManager::instance().mode();
    if (themeLightCard_) themeLightCard_->setSelected(currentTheme == AppSettings::ThemeMode::kLight);
    if (themeDarkCard_) themeDarkCard_->setSelected(currentTheme == AppSettings::ThemeMode::kDark);
    if (themeSystemCard_) themeSystemCard_->setSelected(currentTheme == AppSettings::ThemeMode::kSystem);
    if (themeHint_) {
        const bool dark = ThemeManager::instance().isDark();
        if (currentTheme == AppSettings::ThemeMode::kSystem) {
            themeHint_->setText(QStringLiteral("跟随系统：当前已自动适配为%1主题。")
                                    .arg(dark ? QStringLiteral("深色") : QStringLiteral("浅色")));
        } else {
            themeHint_->setText(QStringLiteral("当前为%1主题 · 点击卡片切换后立即生效，无需重启。")
                                    .arg(AppSettings::themeModeName(currentTheme)));
        }
    }

    // 动效开关
    if (motionCheck_) {
        const QSignalBlocker blocker(motionCheck_);
        motionCheck_->setChecked(motion::enabled());
    }

    // 界面缩放按钮组
    const auto curScale = AppSettings::uiScale();
    if (scaleCompactBtn_) scaleCompactBtn_->setChecked(curScale == AppSettings::UiScale::kCompact);
    if (scaleNormalBtn_) scaleNormalBtn_->setChecked(curScale == AppSettings::UiScale::kNormal);
    if (scaleComfortBtn_) scaleComfortBtn_->setChecked(curScale == AppSettings::UiScale::kComfort);

    const double wanted = AppSettings::uiScaleFactor();
    const double running = runningUiScale();
    const bool pending = !qFuzzyCompare(wanted, running);
    if (restartAppBtn_) restartAppBtn_->setVisible(pending);
    if (uiScaleHint_) {
        const QString reason = scaleFitsReason(wanted);
        QString txt = pending
                          ? QStringLiteral("已保存为 %1%，当前运行 %2%：点击「立即重启生效」应用新缩放。")
                                .arg(static_cast<int>(wanted * 100.0 + 0.5))
                                .arg(static_cast<int>(running * 100.0 + 0.5))
                          : QStringLiteral("当前正以 %1% 缩放运行，字号、间距与图标等比适配。")
                                .arg(static_cast<int>(running * 100.0 + 0.5));
        if (!reason.isEmpty()) txt += QStringLiteral(" ") + reason;
        uiScaleHint_->setText(txt);
    }

    // 开屏策略按钮组
    const auto splashM = AppSettings::splashMode();
    if (splashFirstBtn_) splashFirstBtn_->setChecked(splashM == AppSettings::SplashMode::kFirstRun);
    if (splashAlwaysBtn_) splashAlwaysBtn_->setChecked(splashM == AppSettings::SplashMode::kAlways);
    if (splashNeverBtn_) splashNeverBtn_->setChecked(splashM == AppSettings::SplashMode::kNever);
    if (splashHint_) {
        const QString lastPlayed = AppSettings::lastSplashText();
        switch (splashM) {
            case AppSettings::SplashMode::kAlways:
                splashHint_->setText(
                    QStringLiteral("每次启动播放约 2.8 秒（单击或 Esc 可跳过）%1")
                        .arg(lastPlayed.isEmpty() ? QString()
                                                  : QStringLiteral(" · 上次：%1").arg(lastPlayed)));
                break;
            case AppSettings::SplashMode::kNever:
                splashHint_->setText(QStringLiteral("启动时直接进入主界面，不播放开屏动画。"));
                break;
            case AppSettings::SplashMode::kFirstRun:
            default:
                splashHint_->setText(
                    lastPlayed.isEmpty()
                        ? QStringLiteral("本机尚未播放过：下次启动将完整播放一次。")
                        : QStringLiteral("已于 %1 播放过，后续启动将直接进入界面。").arg(lastPlayed));
                break;
        }
    }

    // 记住账号状态
    const bool loggedIn = session_ != nullptr && session_->isLoggedIn();
    const int rememberedUid = session_ != nullptr ? session_->rememberedUid() : -1;
    const bool hasToken = rememberedUid > 0;
    const bool currentRemembered = loggedIn && rememberedUid == session_->currentUid();
    const bool opted = session_ != nullptr ? session_->rememberAccountOptIn() : true;
    if (rememberCheck_) {
        const QSignalBlocker blocker(rememberCheck_);
        rememberCheck_->setChecked(loggedIn ? currentRemembered : opted);
    }
    if (secRememberSwitch_) {
        const QSignalBlocker blocker(secRememberSwitch_);
        secRememberSwitch_->setChecked(currentRemembered);
    }
    if (rememberHint_) {
        const QString remName = session_ ? session_->rememberedUserName() : QString();
        if (currentRemembered) {
            rememberHint_->setText(
                QStringLiteral("已记住「%1」，下次启动自动登录（仅存免密令牌，不含明文口令）。")
                    .arg(remName.isEmpty() ? QStringLiteral("当前账号") : remName));
        } else if (hasToken) {
            rememberHint_->setText(
                QStringLiteral("本机已记住「%1」，勾选可切换记住当前账号，或点击下方清除。")
                    .arg(remName.isEmpty() ? QStringLiteral("上次账号") : remName));
        } else {
            rememberHint_->setText(
                QStringLiteral("开启后将签发本机免登录令牌，退出登录或修改口令后立即失效。"));
        }
    }
    if (clearRememberBtn_) clearRememberBtn_->setVisible(hasToken);

    // 数据源与路径
    const bool remote = session_ != nullptr && session_->isRemoteBacked();
    if (modeBadge_) {
        modeBadge_->setText(remote ? QStringLiteral("● 云端服务器数据") : QStringLiteral("● 本机离线数据"));
        ThemeManager::instance().setSheet(
            modeBadge_,
            remote ? QStringLiteral(
                         "QLabel { background:#ECFDF5; color:#047857; border:1px solid #A7F3D0; "
                         "border-radius:11px; padding:4px 12px; font-size:11.5px; font-weight:700; }")
                   : QStringLiteral(
                         "QLabel { background:#EFF6FF; color:#1D4ED8; border:1px solid #BFDBFE; "
                         "border-radius:11px; padding:4px 12px; font-size:11.5px; font-weight:700; }"));
    }
    if (dataSourceLabel_) {
        const QString url = (remote && session_->remoteStore() != nullptr)
                                ? session_->remoteStore()->config().baseUrl
                                : QString();
        dataSourceLabel_->setText(
            remote ? QStringLiteral("当前数据源：云端服务器（%1）").arg(url)
                   : QStringLiteral("当前数据源：本机离线 CSV（未连接服务器时自动启用）"));
    }
    if (dataPathLabel_) {
        const QString usersPath = session_ ? session_->usersPath() : QString();
        if (usersPath.isEmpty()) {
            dataPathLabel_->setText(QStringLiteral("账号表：未检测到本地 users.csv（纯云端模式）"));
        } else {
            const QString usersAbs = QFileInfo(usersPath).absoluteFilePath();
            const QString avatarDir = QFileInfo(usersPath).absolutePath() + QStringLiteral("/avatars");
            dataPathLabel_->setText(
                QStringLiteral("账号表：%1\n头像目录：%2")
                    .arg(QDir::toNativeSeparators(usersAbs), QDir::toNativeSeparators(avatarDir)));
        }
    }
}

// ---------------------------------------------------------------------------
// 交互动作
// ---------------------------------------------------------------------------
void PersonalCenterPage::applyInterestsChange(const QStringList& newTags, const QString& toastMsg) {
    if (session_ == nullptr || !session_->isLoggedIn()) return;
    QString err;
    if (!session_->setInterests(newTags, &err)) {
        motion::showToast(this, QStringLiteral("保存兴趣画像失败：%1").arg(err),
                          motion::ToastTone::Warning);
        return;
    }
    motion::showToast(this, toastMsg, motion::ToastTone::Success);
}

void PersonalCenterPage::onAddCustomTag() {
    if (!tagInput_ || !session_ || !session_->isLoggedIn()) return;
    const QString tag = tagInput_->text().trimmed();
    if (tag.isEmpty()) return;

    const ts::UserRecord* me = session_->currentUser();
    if (!me) return;
    QStringList tags;
    for (int i = 0; i < me->interestTags.size(); ++i) tags.push_back(toQt(me->interestTags[i]));
    if (tags.contains(tag)) {
        motion::showToast(this, QStringLiteral("「%1」已在你的兴趣画像中").arg(tag),
                          motion::ToastTone::Info);
        tagInput_->clear();
        return;
    }
    if (tags.size() >= 12) {
        motion::showToast(this, QStringLiteral("兴趣标签最多设置 12 个"),
                          motion::ToastTone::Warning);
        return;
    }
    tags.push_back(tag);
    tagInput_->clear();
    applyInterestsChange(tags, QStringLiteral("已添加「%1」，推荐页同步生效").arg(tag));
}

void PersonalCenterPage::onTogglePresetTag(const QString& tag) {
    if (!session_ || !session_->isLoggedIn()) return;
    const ts::UserRecord* me = session_->currentUser();
    if (!me) return;

    QStringList tags;
    for (int i = 0; i < me->interestTags.size(); ++i) tags.push_back(toQt(me->interestTags[i]));
    if (tags.contains(tag)) {
        tags.removeAll(tag);
        applyInterestsChange(tags, QStringLiteral("已移除兴趣标签「%1」").arg(tag));
    } else {
        if (tags.size() >= 12) {
            motion::showToast(this, QStringLiteral("兴趣标签最多设置 12 个"),
                              motion::ToastTone::Warning);
            return;
        }
        tags.push_back(tag);
        applyInterestsChange(tags, QStringLiteral("已添加「%1」，推荐页同步生效").arg(tag));
    }
}

void PersonalCenterPage::onRemoveTag(const QString& tag) {
    if (!session_ || !session_->isLoggedIn()) return;
    const ts::UserRecord* me = session_->currentUser();
    if (!me) return;

    QStringList tags;
    for (int i = 0; i < me->interestTags.size(); ++i) tags.push_back(toQt(me->interestTags[i]));
    if (!tags.removeOne(tag)) return;
    applyInterestsChange(tags, QStringLiteral("已移除兴趣标签「%1」").arg(tag));
}

void PersonalCenterPage::onToggleSpotFavorite(int poiUid) {
    if (!session_ || !session_->isLoggedIn() || poiUid < 0) return;
    QString err;
    if (!session_->toggleFavorite(poiUid, &err)) {
        motion::showToast(this, QStringLiteral("更新收藏失败：%1").arg(err),
                          motion::ToastTone::Warning);
        return;
    }
    bool nowFav = false;
    if (const auto* me = session_->currentUser()) {
        for (int i = 0; i < me->favorites.size(); ++i) {
            if (me->favorites[i] == poiUid) {
                nowFav = true;
                break;
            }
        }
    }
    motion::showToast(this, nowFav ? QStringLiteral("已加入我的收藏")
                                   : QStringLiteral("已取消收藏"),
                      nowFav ? motion::ToastTone::Success : motion::ToastTone::Info);
}

void PersonalCenterPage::onDeleteMyDiary(int diaryId, const QString& title) {
    if (session_ == nullptr || !session_->isLoggedIn()) return;
    const ts::UserRecord* me = session_->currentUser();
    if (me == nullptr) return;

    const auto ans = QMessageBox::question(
        this, QStringLiteral("确认删除游记"),
        QStringLiteral("确定要删除你发布的游记「%1」吗？删除后将无法恢复。").arg(title));
    if (ans != QMessageBox::Yes) return;

    if (session_->isRemoteBacked() && session_->remoteStore() != nullptr) {
        QString err;
        if (!session_->remoteStore()->deleteDiary(diaryId, &err)) {
            QMessageBox::warning(
                this, QStringLiteral("删除失败"),
                err.isEmpty() ? QStringLiteral("服务器拒绝了删除请求。") : err);
            return;
        }
        refreshActivityTab(true);
    } else if (localDiaryDeleteFn_) {
        if (!localDiaryDeleteFn_(diaryId, me->uid, toQt(me->name))) {
            QMessageBox::warning(this, QStringLiteral("删除失败"),
                                 QStringLiteral("未能删除该游记（仅支持删除自己发布的游记）。"));
            return;
        }
        refreshActivityTab(false);
    } else {
        return;
    }

    refreshHeader();
    refreshPersonaTab();
    emit diariesChanged();
    motion::showToast(this, QStringLiteral("已删除游记「%1」").arg(title),
                      motion::ToastTone::Info, 2200);
}

void PersonalCenterPage::onChangeAvatar() {
    if (session_ == nullptr || !session_->isLoggedIn()) return;
    const QString file = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择头像图片"), QString(),
        QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp *.webp);;所有文件 (*)"));
    if (file.isEmpty()) return;

    QImage image(file);
    if (image.isNull()) {
        motion::showToast(this, QStringLiteral("无法读取所选图片文件"), motion::ToastTone::Warning);
        return;
    }
    QString error;
    if (!session_->setAvatar(image, &error)) {
        motion::showToast(this, QStringLiteral("更新头像失败：%1").arg(error),
                          motion::ToastTone::Warning);
        return;
    }
    if (heroBanner_) {
        heroBanner_->setAvatarFeedback(QStringLiteral("✓ 头像已更新"));
        QTimer::singleShot(3000, this, [this]() {
            if (heroBanner_) heroBanner_->setAvatarFeedback(QString());
        });
    }
    motion::showToast(this, QStringLiteral("个人头像已更新并全局同步"), motion::ToastTone::Success);
}

void PersonalCenterPage::onResetAvatar() {
    if (session_ == nullptr || !session_->isLoggedIn()) return;
    QString error;
    if (!session_->clearAvatar(&error)) {
        motion::showToast(this, error, motion::ToastTone::Warning);
        return;
    }
    motion::showToast(this, QStringLiteral("已恢复默认首字母头像"), motion::ToastTone::Info);
}

void PersonalCenterPage::onQuickToggleTheme() {
    const bool toDark = !ThemeManager::instance().isDark();
    const auto target = toDark ? AppSettings::ThemeMode::kDark : AppSettings::ThemeMode::kLight;
    ThemeManager::instance().setMode(target);
    refreshSettings();
    motion::showToast(this, toDark ? QStringLiteral("已切换至深色护眼主题")
                                   : QStringLiteral("已切换至浅色明亮主题"),
                      motion::ToastTone::Info);
}

void PersonalCenterPage::onSavePassword() {
    if (!session_ || !oldPwdInput_) return;
    if (pwdStatus_) pwdStatus_->hide();

    const QString oldPwd = oldPwdInput_->text();
    const QString newPwd = newPwdInput_->text();
    const QString confirm = confirmPwdInput_->text();

    auto showErr = [&](const QString& msg) {
        if (pwdStatus_) {
            pwdStatus_->setText(msg);
            ThemeManager::instance().setSheet(
                pwdStatus_, QStringLiteral("QLabel { color:#DC2626; font-size:12px; font-weight:600; "
                                           "background:transparent; border:none; }"));
            pwdStatus_->show();
        }
        motion::showToast(this, msg, motion::ToastTone::Warning);
    };

    if (oldPwd.isEmpty()) {
        showErr(QStringLiteral("请输入当前原口令"));
        return;
    }
    if (newPwd.size() < ts::UserService::kMinPasswordLength) {
        showErr(QStringLiteral("新口令至少需要 %1 位").arg(ts::UserService::kMinPasswordLength));
        return;
    }
    if (newPwd != confirm) {
        showErr(QStringLiteral("两次输入的新口令不一致"));
        return;
    }
    if (newPwd == oldPwd) {
        showErr(QStringLiteral("新口令不能与原口令相同"));
        return;
    }

    QString error;
    if (!session_->changePassword(oldPwd, newPwd, &error)) {
        showErr(QStringLiteral("修改失败：%1").arg(error));
        return;
    }
    oldPwdInput_->clear();
    newPwdInput_->clear();
    confirmPwdInput_->clear();
    if (pwdStrengthBar_) pwdStrengthBar_->evaluate(QString());

    const QString okMsg = session_->isRemoteBacked()
                              ? QStringLiteral("口令已同步更新到服务器，下次登录请使用新口令")
                              : QStringLiteral("口令已更新并安全落盘，下次登录请使用新口令");
    if (pwdStatus_) {
        pwdStatus_->setText(okMsg);
        ThemeManager::instance().setSheet(
            pwdStatus_, QStringLiteral("QLabel { color:#059669; font-size:12px; font-weight:600; "
                                       "background:transparent; border:none; }"));
        pwdStatus_->show();
    }
    motion::showToast(this, okMsg, motion::ToastTone::Success);
}

void PersonalCenterPage::onSelectThemeMode(AppSettings::ThemeMode mode) {
    ThemeManager::instance().setMode(mode);
    refreshSettings();
    motion::showToast(this, QStringLiteral("已切换为%1主题").arg(AppSettings::themeModeName(mode)),
                      motion::ToastTone::Success);
}

void PersonalCenterPage::onSelectUiScale(AppSettings::UiScale scale) {
    AppSettings::setUiScale(scale);
    refreshSettings();
    const int pct = static_cast<int>(AppSettings::uiScaleFactor(scale) * 100.0 + 0.5);
    motion::showToast(this, QStringLiteral("已保存界面缩放 %1%（重启后生效）").arg(pct),
                      motion::ToastTone::Info);
}

void PersonalCenterPage::onSelectSplashMode(AppSettings::SplashMode mode) {
    AppSettings::setSplashMode(mode);
    refreshSettings();
    motion::showToast(this,
                      QStringLiteral("开屏策略已更新为：%1").arg(AppSettings::splashModeName(mode)),
                      motion::ToastTone::Success);
}

void PersonalCenterPage::onPreviewSplash() {
    if (previewSplashBtn_) previewSplashBtn_->setEnabled(false);
    {
        SplashScreen splash;
        splash.show();
        splash.run();
    }
    if (previewSplashBtn_) previewSplashBtn_->setEnabled(true);
    motion::showToast(this, QStringLiteral("开屏预览结束（不计入首次启动记录）"),
                      motion::ToastTone::Info);
}

void PersonalCenterPage::onResetSplashFirstRun() {
    AppSettings::resetSplashFirstRun();
    refreshSettings();
    motion::showToast(this, QStringLiteral("已重置首次启动标记，下次启动将播放开屏"),
                      motion::ToastTone::Success);
}

void PersonalCenterPage::onRestartApp() {
    const QString exe = QCoreApplication::applicationFilePath();
    if (!QProcess::startDetached(exe, QStringList())) {
        motion::showToast(this, QStringLiteral("无法重启应用：%1").arg(exe),
                          motion::ToastTone::Warning);
        return;
    }
    QCoreApplication::quit();
}

void PersonalCenterPage::onToggleRemember(bool on) {
    if (session_ == nullptr) return;
    session_->setRememberAccountOptIn(on);
    if (!on) {
        session_->forgetRememberedAccount();
        refreshSettings();
        motion::showToast(this, QStringLiteral("已关闭本机自动登录并清除令牌"),
                          motion::ToastTone::Info);
        return;
    }
    if (!session_->isLoggedIn()) {
        refreshSettings();
        motion::showToast(this, QStringLiteral("下次登录页将默认勾选记住账号"),
                          motion::ToastTone::Info);
        return;
    }
    session_->rememberAccount();
    refreshSettings();
    if (session_->hasRememberedAccount()) {
        motion::showToast(this, QStringLiteral("已记住当前账号，下次启动自动登录"),
                          motion::ToastTone::Success);
    } else {
        motion::showToast(this, QStringLiteral("未能写入免登录令牌，请重新登录后重试"),
                          motion::ToastTone::Warning);
    }
}

void PersonalCenterPage::onClearRemembered() {
    if (session_ == nullptr) return;
    session_->forgetRememberedAccount();
    refreshSettings();
    motion::showToast(this, QStringLiteral("本机免登录令牌已清除"), motion::ToastTone::Info);
}

void PersonalCenterPage::onOpenDataDir() {
    const QString dir = session_ ? session_->usersPath() : QString();
    QDir target = dir.isEmpty() ? QDir(QDir::currentPath() + QStringLiteral("/data/users"))
                                : QDir(QFileInfo(dir).absolutePath());
    if (!target.exists()) QDir().mkpath(target.absolutePath());
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(target.absolutePath()))) {
        motion::showToast(this, QStringLiteral("无法打开目录：%1").arg(target.absolutePath()),
                          motion::ToastTone::Warning);
    }
}

void PersonalCenterPage::onCopyDataDir() {
    const QString dir = session_ ? session_->usersPath() : QString();
    const QString path = dir.isEmpty() ? QDir(QDir::currentPath() + QStringLiteral("/data/users")).absolutePath()
                                       : QFileInfo(dir).absolutePath();
    if (QClipboard* cb = QApplication::clipboard()) {
        cb->setText(QDir::toNativeSeparators(path));
        motion::showToast(this, QStringLiteral("数据目录路径已复制到剪贴板"),
                          motion::ToastTone::Success);
    }
}

void PersonalCenterPage::onResetSettings() {
    AppSettings::resetStartupPreferences();
    motion::setEnabled(AppSettings::motionEnabled());
    ThemeManager::instance().setMode(AppSettings::themeMode());
    refreshSettings();
    motion::showToast(this, QStringLiteral("已恢复全部本机默认偏好设置"),
                      motion::ToastTone::Success);
}

}  // namespace travel::ui
