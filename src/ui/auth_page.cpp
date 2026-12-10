// src/ui/auth_page.cpp
#include "auth_page.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "app_icons.h"
#include "app_theme.h"
#include "local_backend.h"
#include "motion.h"
#include "remote_store.h"
#include "services/user_service.h"
#include "user_session.h"

namespace travel::ui {

namespace {

const QString kErrorTextStyle = QStringLiteral("color:#b91c1c; font-size:12px;");
const QString kFieldErrorStyle =
    QStringLiteral("QLineEdit { border:1px solid #ef4444; border-radius:8px; padding:8px 10px; }");

// 表单字段：标签在上、输入框在下，比 QFormLayout 更宽松，长文案不会把输入框挤窄
QLabel* addFieldLabel(QVBoxLayout* layout, const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setStyleSheet(QStringLiteral("color:#334155; font-size:12.5px; font-weight:600;"));
    layout->addWidget(label);
    return label;
}

QLabel* makeErrorLabel(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setWordWrap(true);
    label->setStyleSheet(kErrorTextStyle);
    label->hide();
    return label;
}

// 一条卖点：圆点 + 标题 + 说明，用在左侧深色品牌栏
QWidget* makeSellingPoint(const QString& title, const QString& desc, QWidget* parent) {
    auto* box = new QWidget(parent);
    box->setStyleSheet(QStringLiteral("background:transparent;"));
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    auto* dot = new QLabel(box);
    dot->setFixedSize(8, 8);
    dot->setStyleSheet(QStringLiteral(
        "background: qradialgradient(cx:0.5, cy:0.5, radius:0.9,"
        "stop:0 #7DD3FC, stop:1 #0BA5C7); border-radius:4px;"));
    auto* dotWrap = new QVBoxLayout();
    dotWrap->setContentsMargins(0, 6, 0, 0);
    dotWrap->addWidget(dot);
    dotWrap->addStretch(1);
    row->addLayout(dotWrap);

    auto* col = new QVBoxLayout();
    col->setSpacing(2);
    auto* titleLabel = new QLabel(title, box);
    titleLabel->setStyleSheet(
        QStringLiteral("color:#E9F0FA; font-size:13px; font-weight:700; background:transparent;"));
    auto* descLabel = new QLabel(desc, box);
    descLabel->setWordWrap(true);
    descLabel->setStyleSheet(
        QStringLiteral("color:#7E93AE; font-size:11.5px; background:transparent;"));
    col->addWidget(titleLabel);
    col->addWidget(descLabel);
    row->addLayout(col, 1);
    return box;
}

}  // namespace

AuthPage::AuthPage(UserSession* session, QWidget* parent) : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("AuthPage"));
    setStyleSheet(QStringLiteral("QWidget#AuthPage { background:%1; }")
                      .arg(QString::fromUtf8(bg::kCanvas)));

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(createBrandPanel());
    root->addWidget(createFormPanel(), 1);

    connect(loginTabBtn_, &QPushButton::clicked, this, [this]() { switchTab(0); });
    connect(registerTabBtn_, &QPushButton::clicked, this, [this]() { switchTab(1); });
    connect(adminTabBtn_, &QPushButton::clicked, this, [this]() { switchTab(2); });
    connect(skipBtn_, &QPushButton::clicked, this, &AuthPage::skipRequested);
    switchTab(0);

    refresh();
}

// ---------------------------------------------------------------------------
// 左侧：品牌面板（深色渐变，说明这套系统是什么）
// ---------------------------------------------------------------------------
QWidget* AuthPage::createBrandPanel() {
    // 竖长比例的深色栏：与首页横幅同一套「深海 + 极光 + 航线」语言，
    // 让登录页和进站后的界面看起来是同一个产品，而不是两个模板拼起来的。
    auto* panel = new GradientPanel(GradientPanel::Surface::AuthWide, this);
    panel->setObjectName(QStringLiteral("AuthBrand"));
    panel->setFixedWidth(400);
    panel->setStyleSheet(QStringLiteral("QLabel { background: transparent; }"));

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(38, 44, 38, 34);
    layout->setSpacing(0);

    // 品牌行
    auto* brandRow = new QHBoxLayout();
    brandRow->setSpacing(11);
    auto* logo = new QLabel(panel);
    logo->setPixmap(makeBrandLogoPixmap(44));
    logo->setFixedSize(44, 44);
    brandRow->addWidget(logo);

    auto* brandCol = new QVBoxLayout();
    brandCol->setSpacing(1);
    auto* brandTitle = new QLabel(QStringLiteral("智游 · TravelAI"), panel);
    brandTitle->setStyleSheet(
        QStringLiteral("color:#F6FAFF; font-size:16px; font-weight:800; background:transparent;"));
    auto* brandSub = new QLabel(QStringLiteral("全流程智能出行平台"), panel);
    brandSub->setStyleSheet(QStringLiteral("color:#7E93AE; font-size:11.5px; background:transparent;"));
    brandCol->addWidget(brandTitle);
    brandCol->addWidget(brandSub);
    brandRow->addLayout(brandCol, 1);
    layout->addLayout(brandRow);

    layout->addSpacing(46);

    auto* hero = new QLabel(QStringLiteral("把每一次出行\n都算得明明白白"), panel);
    hero->setStyleSheet(QStringLiteral(
        "color:#FFFFFF; font-size:30px; font-weight:800; background:transparent;"));
    layout->addWidget(hero);

    layout->addSpacing(14);
    auto* heroDesc = new QLabel(
        QStringLiteral("459 个真实景点、自研最短路与 TSP 规划。\n"
                       "登录后画像、收藏与足迹会跟着账号走。"),
        panel);
    heroDesc->setWordWrap(true);
    heroDesc->setStyleSheet(QStringLiteral("color: rgba(196,214,236,0.78); font-size:12.5px;"
                                          "background:transparent;"));
    layout->addWidget(heroDesc);

    layout->addSpacing(38);
    layout->addWidget(makeSellingPoint(
        QStringLiteral("身份即画像"), QStringLiteral("推荐按你的兴趣重排，而不是热门榜"),
        panel));
    layout->addSpacing(18);
    layout->addWidget(makeSellingPoint(
        QStringLiteral("收藏与足迹跨设备"), QStringLiteral("账号在服务器校验，换设备也能续上"),
        panel));
    layout->addSpacing(18);
    layout->addWidget(makeSellingPoint(
        QStringLiteral("断网也能用"), QStringLiteral("服务器不可达时回退本地快照"),
        panel));

    layout->addStretch(1);

    auto* foot = new QLabel(QStringLiteral("C++17 · Qt 6 · 全自研数据结构"), panel);
    foot->setStyleSheet(QStringLiteral("color:#6C82A0; font-size:11px; background:transparent;"));
    layout->addWidget(foot);
    return panel;
}

// ---------------------------------------------------------------------------
// 右侧：登录 / 注册切换卡片
// ---------------------------------------------------------------------------
QWidget* AuthPage::createFormPanel() {
    auto* body = new QWidget(this);
    body->setObjectName(QStringLiteral("AuthBody"));
    // 必须带选择器：无选择器的 background 会传播到所有子控件，把按钮渐变一起擦掉
    body->setStyleSheet(QStringLiteral("QWidget#AuthBody { background:%1; }")
                            .arg(QString::fromUtf8(bg::kCanvas)));
    auto* bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(34, 28, 34, 22);
    bodyLayout->setSpacing(0);
    bodyLayout->addStretch(1);

    auto* card = new QFrame(body);
    card->setObjectName(QStringLiteral("AuthCard"));
    card->setMinimumWidth(380);
    card->setMaximumWidth(470);
    card->setStyleSheet(QStringLiteral(
        "QFrame#AuthCard { background:#FFFFFF; border:1px solid %1; border-radius:18px; }")
                            .arg(QString::fromUtf8(line::kHair)));
    applyCardShadow(card, 34, 12, 34);
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 26, 28, 22);
    cardLayout->setSpacing(0);

    auto* title = new QLabel(QStringLiteral("欢迎回来"), card);
    title->setStyleSheet(QStringLiteral("color:%1; font-size:21px; font-weight:800;"
                                        "background:transparent;")
                             .arg(QString::fromUtf8(ink::kTitle)));
    cardLayout->addWidget(title);
    cardLayout->addSpacing(4);
    auto* subtitle = new QLabel(QStringLiteral("请选择「用户登录 / 注册」进入旅友端，或切换至「管理员入口」进入后台。"), card);
    subtitle->setWordWrap(true);
    subtitle->setStyleSheet(QStringLiteral("color:%1; font-size:12.5px; background:transparent;")
                                .arg(QString::fromUtf8(ink::kMuted)));
    cardLayout->addWidget(subtitle);
    cardLayout->addSpacing(16);

    // 三分流 Tab：用户登录 / 注册账号 / 管理员入口（彻底区分双端边界）
    auto* tabRow = new QHBoxLayout();
    tabRow->setSpacing(6);
    loginTabBtn_ = new QPushButton(QStringLiteral("👤 用户登录"), card);
    loginTabBtn_->setCheckable(true);
    loginTabBtn_->setCursor(Qt::PointingHandCursor);
    loginTabBtn_->setFixedHeight(38);
    registerTabBtn_ = new QPushButton(QStringLiteral("✨ 注册账号"), card);
    registerTabBtn_->setCheckable(true);
    registerTabBtn_->setCursor(Qt::PointingHandCursor);
    registerTabBtn_->setFixedHeight(38);
    adminTabBtn_ = new QPushButton(QStringLiteral("🛡 管理员入口"), card);
    adminTabBtn_->setCheckable(true);
    adminTabBtn_->setCursor(Qt::PointingHandCursor);
    adminTabBtn_->setFixedHeight(38);
    const QString tabStyle = QStringLiteral(
                            "QPushButton { background:#EFF3FA; color:%1; border:1px solid transparent;"
                            "border-radius:10px; font-size:12.5px; font-weight:600; padding:0px 4px; }"
                            "QPushButton:hover { background:#E4EBF7; color:%2; }"
                            "QPushButton:checked { background:%3; color:#FFFFFF; font-weight:700; }")
                                .arg(QString::fromUtf8(ink::kMuted), QString::fromUtf8(brand::kDeep),
                                     QString::fromUtf8(brand::kMain));
    const QString adminTabStyle = QStringLiteral(
                            "QPushButton { background:#F5F3FF; color:#6D28D9; border:1px solid #DDD6FE;"
                            "border-radius:10px; font-size:12.5px; font-weight:700; padding:0px 4px; }"
                            "QPushButton:hover { background:#EDE9FE; color:#5B21B6; }"
                            "QPushButton:checked { background:#7C3AED; color:#FFFFFF; border-color:#7C3AED; }");
    loginTabBtn_->setStyleSheet(tabStyle);
    registerTabBtn_->setStyleSheet(tabStyle);
    adminTabBtn_->setStyleSheet(adminTabStyle);
    tabRow->addWidget(loginTabBtn_, 1);
    tabRow->addWidget(registerTabBtn_, 1);
    tabRow->addWidget(adminTabBtn_, 1);
    cardLayout->addLayout(tabRow);
    cardLayout->addSpacing(16);

    forms_ = new QStackedWidget(card);
    forms_->addWidget(createLoginForm());
    forms_->addWidget(createRegisterForm());
    forms_->addWidget(createAdminForm());
    cardLayout->addWidget(forms_);

    cardLayout->addSpacing(14);

    // 服务器托管提示：只在托管时出现
    remoteNote_ = new QLabel(card);
    remoteNote_->setWordWrap(true);
    remoteNote_->hide();
    remoteNote_->setStyleSheet(QStringLiteral(
        "color:#8A5300; background:%1; border:1px solid #F3DEB6; border-radius:9px;"
        "padding:8px 10px; font-size:11.5px;")
                                   .arg(QString::fromUtf8(brand::kSandSoft)));
    cardLayout->addWidget(remoteNote_);

    skipBtn_ = new QPushButton(card);
    skipBtn_->setFlat(true);
    skipBtn_->setCursor(Qt::PointingHandCursor);
    skipBtn_->setFixedHeight(26);
    skipBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:transparent; color:%1; font-size:12.5px; border:none;"
        "padding:0px; }"
        "QPushButton:hover { color:%2; text-decoration:underline; }")
                                .arg(QString::fromUtf8(ink::kMuted), QString::fromUtf8(brand::kDeep)));
    cardLayout->addWidget(skipBtn_);

    auto* center = new QHBoxLayout();
    center->addStretch(1);
    center->addWidget(card, 0, Qt::AlignHCenter | Qt::AlignVCenter);
    center->addStretch(1);
    bodyLayout->addLayout(center);
    bodyLayout->addStretch(1);

    auto* foot = new QLabel(QStringLiteral("口令以「每用户独立盐」保存摘要，CSV 与网络传输中都没有明文。"), body);
    foot->setAlignment(Qt::AlignCenter);
    foot->setStyleSheet(QStringLiteral("color:%1; font-size:11px; background:transparent;")
                            .arg(QString::fromUtf8(ink::kFaint)));
    bodyLayout->addWidget(foot);
    return body;
}

QWidget* AuthPage::createLoginForm() {
    auto* form = new QWidget();
    auto* layout = new QVBoxLayout(form);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);

    identityLabel_ = new QLabel(form);
    identityLabel_->setWordWrap(true);
    layout->addWidget(identityLabel_);
    layout->addSpacing(9);

    addFieldLabel(layout, QStringLiteral("用户名"), form);
    loginNameInput_ = new QLineEdit(form);
    loginNameInput_->setPlaceholderText(QStringLiteral("请输入用户名"));
    loginNameInput_->setMinimumHeight(38);
    layout->addWidget(loginNameInput_);
    layout->addSpacing(9);

    addFieldLabel(layout, QStringLiteral("口令"), form);
    auto* pwdRow = new QHBoxLayout();
    pwdRow->setSpacing(8);
    loginPasswordInput_ = new QLineEdit(form);
    loginPasswordInput_->setPlaceholderText(QStringLiteral("请输入口令"));
    loginPasswordInput_->setEchoMode(QLineEdit::Password);
    loginPasswordInput_->setMinimumHeight(38);
    loginEyeBtn_ = createPasswordEye(loginPasswordInput_);
    pwdRow->addWidget(loginPasswordInput_, 1);
    pwdRow->addWidget(loginEyeBtn_);
    layout->addLayout(pwdRow);

    loginErrorLabel_ = makeErrorLabel(form);
    layout->addWidget(loginErrorLabel_);

    rememberNameCheck_ = new QCheckBox(QStringLiteral("记住账号（下次自动登录）"), form);
    rememberNameCheck_->setToolTip(
        QStringLiteral("在本机保存免登录令牌，不保存明文口令；退出登录或修改口令后失效"));
    layout->addWidget(rememberNameCheck_);
    auto* rememberHint = new QLabel(
        QStringLiteral("令牌仅存在本机；退出登录后需重新输入口令"), form);
    rememberHint->setWordWrap(true);
    rememberHint->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:11px;"));
    layout->addWidget(rememberHint);
    layout->addSpacing(10);

    loginBtn_ = new QPushButton(QStringLiteral("登录"), form);
    loginBtn_->setMinimumHeight(44);
    loginBtn_->setCursor(Qt::PointingHandCursor);
    layout->addWidget(loginBtn_);
    layout->addSpacing(8);

    auto* demoRow = new QHBoxLayout();
    auto* fillDemoBtn = new QPushButton(QStringLiteral("填入演示账号"), form);
    fillDemoBtn->setFlat(true);
    fillDemoBtn->setCursor(Qt::PointingHandCursor);
    fillDemoBtn->setFixedHeight(22);
    fillDemoBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:transparent; color:#2563eb; font-size:12px; border:none;"
        "padding:0px; }"
        "QPushButton:hover { text-decoration:underline; }"));
    fillDemoBtn->setToolTip(QStringLiteral("演示账号口令统一为 demo1234，点击只做填入，不会绕过校验"));
    demoRow->addWidget(fillDemoBtn);
    demoRow->addStretch(1);
    auto* switchSrvBtn = new QPushButton(QStringLiteral("⚙ 切换服务器"), form);
    switchSrvBtn->setFlat(true);
    switchSrvBtn->setCursor(Qt::PointingHandCursor);
    switchSrvBtn->setFixedHeight(22);
    switchSrvBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:transparent; color:#0f766e; font-size:12px; font-weight:600;"
        "border:none; padding:0px; }"
        "QPushButton:hover { text-decoration:underline; }"));
    switchSrvBtn->setToolTip(QStringLiteral("配置本机 / 局域网主机 / 云端平台服务器地址，实现多机用户互通"));
    connect(switchSrvBtn, &QPushButton::clicked, this, [this]() {
        if (session_ == nullptr) return;
        const QString cur = (session_->remoteStore() != nullptr)
                                ? session_->remoteStore()->config().baseUrl
                                : travel::net::RemoteConfig::load().baseUrl;
        bool ok = false;
        const QString url = QInputDialog::getText(
            this, QStringLiteral("连接互通平台服务器"),
            QStringLiteral("输入平台服务器地址（如本机 http://127.0.0.1:8710 或局域网 http://192.168.x.x:8710）："),
            QLineEdit::Normal, cur, &ok).trimmed();
        if (!ok || url.isEmpty()) return;
        QString err;
        if (!session_->connectToServer(url, &err)) {
            QMessageBox::warning(this, QStringLiteral("连接失败"), err);
            return;
        }
        refresh();
        QMessageBox::information(this, QStringLiteral("连接成功"),
                                 QStringLiteral("已切换至互通平台：%1").arg(url));
    });
    demoRow->addWidget(switchSrvBtn);
    layout->addLayout(demoRow);

    // 回车流转：用户名回车 -> 未填口令则跳口令，否则直接登录；口令回车 -> 登录
    connect(loginNameInput_, &QLineEdit::returnPressed, this, [this]() {
        if (loginPasswordInput_->text().isEmpty()) {
            loginPasswordInput_->setFocus();
        } else {
            doLogin();
        }
    });
    connect(loginPasswordInput_, &QLineEdit::returnPressed, this, &AuthPage::doLogin);
    connect(loginBtn_, &QPushButton::clicked, this, &AuthPage::doLogin);

    connect(fillDemoBtn, &QPushButton::clicked, this, [this]() {
        if (session_ == nullptr) return;
        // 优先选用普通用户演示账号（云端库中 xiaoyu 为历史管理员，chenmo 在云端与本地均为普通用户）
        QString demoName;
        for (const char* cand : {"chenmo", "linxi", "xiaoyu"}) {
            const ts::UserRecord* u = session_->service()->findByName(cand);
            if (u != nullptr && u->role != ts::UserRole::kAdmin) {
                demoName = QString::fromLatin1(cand);
                break;
            }
        }
        if (demoName.isEmpty() && session_->service()->findByName("xiaoyu") != nullptr) {
            demoName = QStringLiteral("xiaoyu");
        }
        if (demoName.isEmpty()) {
            showLoginError(QStringLiteral("当前用户表中未找到演示账号"), nullptr);
            return;
        }
        loginNameInput_->setText(demoName);
        loginPasswordInput_->setText(QStringLiteral("demo1234"));
        clearLoginError();
        loginPasswordInput_->setFocus();
        loginPasswordInput_->selectAll();
    });

    return form;
}

QWidget* AuthPage::createRegisterForm() {
    auto* form = new QWidget();
    auto* layout = new QVBoxLayout(form);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);

    addFieldLabel(layout, QStringLiteral("用户名"), form);
    registerNameInput_ = new QLineEdit(form);
    registerNameInput_->setPlaceholderText(QStringLiteral("3–32 个字符，注册后不可修改"));
    registerNameInput_->setMinimumHeight(38);
    layout->addWidget(registerNameInput_);

    registerHintLabel_ = new QLabel(QStringLiteral("首个注册的账号将自动成为管理员；口令至少 6 位。"), form);
    registerHintLabel_->setWordWrap(true);
    registerHintLabel_->setStyleSheet(QStringLiteral("color:#64748b; font-size:11.5px;"));
    layout->addWidget(registerHintLabel_);
    layout->addSpacing(6);

    addFieldLabel(layout, QStringLiteral("口令"), form);
    auto* pwdRow = new QHBoxLayout();
    pwdRow->setSpacing(8);
    registerPasswordInput_ = new QLineEdit(form);
    registerPasswordInput_->setPlaceholderText(
        QStringLiteral("至少 %1 位").arg(ts::UserService::kMinPasswordLength));
    registerPasswordInput_->setEchoMode(QLineEdit::Password);
    registerPasswordInput_->setMinimumHeight(38);
    registerEyeBtn_ = createPasswordEye(registerPasswordInput_);
    pwdRow->addWidget(registerPasswordInput_, 1);
    pwdRow->addWidget(registerEyeBtn_);
    layout->addLayout(pwdRow);
    layout->addSpacing(6);

    addFieldLabel(layout, QStringLiteral("确认口令"), form);
    registerConfirmInput_ = new QLineEdit(form);
    registerConfirmInput_->setPlaceholderText(QStringLiteral("再输入一次"));
    registerConfirmInput_->setEchoMode(QLineEdit::Password);
    registerConfirmInput_->setMinimumHeight(38);
    layout->addWidget(registerConfirmInput_);

    registerErrorLabel_ = makeErrorLabel(form);
    layout->addWidget(registerErrorLabel_);
    layout->addSpacing(10);

    registerBtn_ = new QPushButton(QStringLiteral("注册并登录"), form);
    registerBtn_->setMinimumHeight(44);
    registerBtn_->setCursor(Qt::PointingHandCursor);
    layout->addWidget(registerBtn_);

    connect(registerNameInput_, &QLineEdit::textChanged, this, &AuthPage::updateRegisterHint);
    connect(registerPasswordInput_, &QLineEdit::returnPressed, this,
            [this]() { registerConfirmInput_->setFocus(); });
    connect(registerConfirmInput_, &QLineEdit::returnPressed, this, &AuthPage::doRegister);
    connect(registerBtn_, &QPushButton::clicked, this, &AuthPage::doRegister);
    return form;
}

QWidget* AuthPage::createAdminForm() {
    auto* form = new QWidget();
    auto* layout = new QVBoxLayout(form);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(7);

    auto* banner = new QLabel(
        QStringLiteral("🛡 管理员专属认证通道\n仅管理员账号可进入独立管理控制台（读取用户数据 / 封禁账号 / 删评 / 违禁词）"),
        form);
    banner->setWordWrap(true);
    banner->setStyleSheet(QStringLiteral(
        "background:#F5F3FF; color:#5B21B6; border:1px solid #DDD6FE;"
        "border-radius:9px; padding:8px 10px; font-size:11.5px; font-weight:600;"));
    layout->addWidget(banner);
    layout->addSpacing(8);

    addFieldLabel(layout, QStringLiteral("管理员账号"), form);
    adminNameInput_ = new QLineEdit(form);
    adminNameInput_->setPlaceholderText(QStringLiteral("请输入管理员账号（默认 admin）"));
    adminNameInput_->setMinimumHeight(38);
    layout->addWidget(adminNameInput_);
    layout->addSpacing(8);

    addFieldLabel(layout, QStringLiteral("管理员密码"), form);
    auto* pwdRow = new QHBoxLayout();
    pwdRow->setSpacing(8);
    adminPasswordInput_ = new QLineEdit(form);
    adminPasswordInput_->setPlaceholderText(QStringLiteral("请输入管理员密码"));
    adminPasswordInput_->setEchoMode(QLineEdit::Password);
    adminPasswordInput_->setMinimumHeight(38);
    adminEyeBtn_ = createPasswordEye(adminPasswordInput_);
    pwdRow->addWidget(adminPasswordInput_, 1);
    pwdRow->addWidget(adminEyeBtn_);
    layout->addLayout(pwdRow);

    adminErrorLabel_ = makeErrorLabel(form);
    layout->addWidget(adminErrorLabel_);
    layout->addSpacing(10);

    adminLoginBtn_ = new QPushButton(QStringLiteral("🛡 验证并进入管理员模式"), form);
    adminLoginBtn_->setMinimumHeight(44);
    adminLoginBtn_->setCursor(Qt::PointingHandCursor);
    adminLoginBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:#7C3AED; color:#FFFFFF; border:none; border-radius:10px;"
        "font-size:13.5px; font-weight:700; }"
        "QPushButton:hover { background:#6D28D9; }"
        "QPushButton:pressed { background:#5B21B6; }"));
    layout->addWidget(adminLoginBtn_);
    layout->addSpacing(8);

    auto* webAdminBtn = new QPushButton(QStringLiteral("🌐 在浏览器打开独立 Web 管理后台 (/admin)"), form);
    webAdminBtn->setProperty("role", QStringLiteral("secondary"));
    webAdminBtn->setCursor(Qt::PointingHandCursor);
    webAdminBtn->setMinimumHeight(34);
    connect(webAdminBtn, &QPushButton::clicked, this, [this]() {
        QString url;
        if (session_ != nullptr && session_->isRemoteBacked() && session_->remoteStore() != nullptr) {
            url = session_->remoteStore()->config().baseUrl;
        } else {
            QString err;
            if (!LocalBackend::ensureRunning(&url, &err)) {
                QMessageBox::warning(this, QStringLiteral("无法启动本地后端"), err);
                return;
            }
            if (session_ != nullptr) {
                session_->connectLocalBackend();
                refresh();
            }
        }
        while (url.endsWith(QLatin1Char('/'))) url.chop(1);
        QDesktopServices::openUrl(QUrl(url + QStringLiteral("/admin")));
    });
    layout->addWidget(webAdminBtn);

    connect(adminNameInput_, &QLineEdit::returnPressed, this, [this]() {
        if (adminPasswordInput_->text().isEmpty()) {
            adminPasswordInput_->setFocus();
        } else {
            doAdminLogin();
        }
    });
    connect(adminPasswordInput_, &QLineEdit::returnPressed, this, &AuthPage::doAdminLogin);
    connect(adminLoginBtn_, &QPushButton::clicked, this, &AuthPage::doAdminLogin);
    return form;
}

QPushButton* AuthPage::createPasswordEye(QLineEdit* passwordInput) {
    auto* eye = new QPushButton(QStringLiteral("显示"));
    eye->setProperty("role", QStringLiteral("secondary"));
    eye->setCheckable(true);
    eye->setCursor(Qt::PointingHandCursor);
    eye->setFixedSize(60, 38);
    eye->setStyleSheet(QStringLiteral(
        "QPushButton { padding:0px; font-size:12px; font-weight:600; }"
        "QPushButton:checked { background:#e0f2fe; color:#0369a1; border-color:#7dd3fc; }"));
    connect(eye, &QPushButton::toggled, this, [eye, passwordInput](bool on) {
        passwordInput->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
        eye->setText(on ? QStringLiteral("隐藏") : QStringLiteral("显示"));
    });
    return eye;
}

// ---------------------------------------------------------------------------
// Tab 与状态同步
// ---------------------------------------------------------------------------
void AuthPage::switchTab(int index) {
    if (forms_ == nullptr) return;
    const int clamped = qBound(0, index, 2);
    motion::switchStack(forms_, clamped, motion::Axis::Horizontal);
    loginTabBtn_->setChecked(clamped == 0);
    registerTabBtn_->setChecked(clamped == 1);
    if (adminTabBtn_ != nullptr) adminTabBtn_->setChecked(clamped == 2);
    clearLoginError();
    clearRegisterError();
    clearAdminError();
    if (clamped == 0) {
        loginTabBtn_->setFocus();
    } else if (clamped == 1) {
        registerNameInput_->setFocus();
    } else if (adminNameInput_ != nullptr) {
        adminNameInput_->setFocus();
    }
}

void AuthPage::showLoginTab() { switchTab(0); }

void AuthPage::showRegisterTab() { switchTab(1); }

void AuthPage::showAdminTab() { switchTab(2); }

void AuthPage::setSkipText(const QString& text) {
    if (skipBtn_ == nullptr) return;
    skipBtn_->setText(text);
    skipBtn_->setVisible(!text.isEmpty());
}

bool AuthPage::isLoggedIn() const { return session_ != nullptr && session_->isLoggedIn(); }

void AuthPage::refresh() {
    if (session_ == nullptr) return;

    // 记住的用户名只在未登录时回填，避免覆盖掉正在输入的内容
    if (loginNameInput_ != nullptr && !session_->isLoggedIn() &&
        loginNameInput_->text().trimmed().isEmpty()) {
        const QString remembered = session_->rememberedUserName();
        if (!remembered.isEmpty()) loginNameInput_->setText(remembered);
    }
    // 「记住账号」默认沿用上次的选择（默认勾选）；已存在免登录令牌时也保持勾选
    if (rememberNameCheck_ != nullptr) {
        rememberNameCheck_->setChecked(session_->rememberAccountOptIn() ||
                                       session_->hasRememberedAccount());
    }
    if (loginPasswordInput_ != nullptr) loginPasswordInput_->clear();
    if (registerPasswordInput_ != nullptr) registerPasswordInput_->clear();
    if (registerConfirmInput_ != nullptr) registerConfirmInput_->clear();
    if (adminPasswordInput_ != nullptr) adminPasswordInput_->clear();
    clearLoginError();
    clearRegisterError();
    clearAdminError();
    updateIdentityBanner();

    if (remoteNote_ != nullptr) {
        const bool remote = session_->isRemoteBacked();
        remoteNote_->setVisible(true);
        if (remote && session_->remoteStore() != nullptr) {
            remoteNote_->setText(
                QStringLiteral("🌐 云端互通在线：%1（普通演示：chenmo / demo1234）")
                    .arg(session_->remoteStore()->config().baseUrl));
        } else {
            remoteNote_->setText(
                QStringLiteral("当前本地模式（演示：chenmo / demo1234；管理员入口验证时将自动拉起后端）"));
        }
    }
}

void AuthPage::updateIdentityBanner() {
    if (identityLabel_ == nullptr || session_ == nullptr) return;
    const ts::UserRecord* me = session_->currentUser();
    if (me != nullptr) {
        const bool admin = me->role == ts::UserRole::kAdmin;
        identityLabel_->setText(QStringLiteral("当前身份：%1%2 · uid=%3")
                                    .arg(QString::fromStdString(me->name),
                                         admin ? QStringLiteral("（管理员）") : QString())
                                    .arg(me->uid));
        identityLabel_->setStyleSheet(QStringLiteral(
            "background:#ecfdf5; color:#065f46; border:1px solid #a7f3d0;"
            "border-radius:8px; padding:7px 10px; font-size:12px; font-weight:600;"));
    } else {
        identityLabel_->setText(
            QStringLiteral("当前身份：游客 · 登录后可同步兴趣画像、收藏与足迹"));
        identityLabel_->setStyleSheet(QStringLiteral(
            "background:#f8fafc; color:#475569; border:1px solid #e2e8f0;"
            "border-radius:8px; padding:7px 10px; font-size:12px;"));
    }
}

void AuthPage::updateRegisterHint(const QString& text) {
    if (registerHintLabel_ == nullptr || session_ == nullptr) return;
    const QString name = text.trimmed();
    if (name.isEmpty()) {
        registerHintLabel_->setText(
            QStringLiteral("首个注册的账号将自动成为管理员；口令至少 6 位。"));
        registerHintLabel_->setStyleSheet(QStringLiteral("color:#64748b; font-size:11.5px;"));
        return;
    }
    if (session_->service()->findByName(name.toStdString()) != nullptr) {
        registerHintLabel_->setText(QStringLiteral("「%1」已被占用，换一个用户名").arg(name));
        registerHintLabel_->setStyleSheet(QStringLiteral("color:#b91c1c; font-size:11.5px;"));
    } else if (session_->service()->userCount() == 0) {
        registerHintLabel_->setText(QStringLiteral("「%1」可用 · 它将成为系统首位管理员").arg(name));
        registerHintLabel_->setStyleSheet(QStringLiteral("color:#1d4ed8; font-size:11.5px;"));
    } else {
        registerHintLabel_->setText(QStringLiteral("「%1」可用").arg(name));
        registerHintLabel_->setStyleSheet(QStringLiteral("color:#047857; font-size:11.5px;"));
    }
}

void AuthPage::clearFieldStyles() {
    for (QLineEdit* field : {loginNameInput_, loginPasswordInput_, registerNameInput_,
                             registerPasswordInput_, registerConfirmInput_,
                             adminNameInput_, adminPasswordInput_}) {
        if (field != nullptr) field->setStyleSheet(QString());
    }
}

void AuthPage::showLoginError(const QString& text, QLineEdit* field) {
    if (loginErrorLabel_ != nullptr) {
        loginErrorLabel_->setText(text);
        loginErrorLabel_->show();
    }
    if (field != nullptr) {
        field->setStyleSheet(kFieldErrorStyle);
        field->setFocus();
        field->selectAll();
    }
}

void AuthPage::clearLoginError() {
    if (loginErrorLabel_ != nullptr) {
        loginErrorLabel_->clear();
        loginErrorLabel_->hide();
    }
}

void AuthPage::showRegisterError(const QString& text, QLineEdit* field) {
    if (registerErrorLabel_ != nullptr) {
        registerErrorLabel_->setText(text);
        registerErrorLabel_->show();
    }
    if (field != nullptr) {
        field->setStyleSheet(kFieldErrorStyle);
        field->setFocus();
        field->selectAll();
    }
}

void AuthPage::clearRegisterError() {
    if (registerErrorLabel_ != nullptr) {
        registerErrorLabel_->clear();
        registerErrorLabel_->hide();
    }
}

void AuthPage::showAdminError(const QString& text, QLineEdit* field) {
    if (adminErrorLabel_ != nullptr) {
        adminErrorLabel_->setText(text);
        adminErrorLabel_->show();
    }
    if (field != nullptr) {
        field->setStyleSheet(kFieldErrorStyle);
        field->setFocus();
        field->selectAll();
    }
}

void AuthPage::clearAdminError() {
    if (adminErrorLabel_ != nullptr) {
        adminErrorLabel_->clear();
        adminErrorLabel_->hide();
    }
}

// ---------------------------------------------------------------------------
// 提交
// ---------------------------------------------------------------------------
void AuthPage::doLogin() {
    if (session_ == nullptr) return;
    const QString name = loginNameInput_->text().trimmed();
    clearFieldStyles();
    clearLoginError();

    if (name.isEmpty()) {
        showLoginError(QStringLiteral("请输入用户名"), loginNameInput_);
        return;
    }
    if (loginPasswordInput_->text().isEmpty()) {
        showLoginError(QStringLiteral("请输入口令"), loginPasswordInput_);
        return;
    }

    QString error;
    int remaining = 0;
    if (!session_->login(name, loginPasswordInput_->text(), &error, &remaining)) {
        showLoginError(error, loginPasswordInput_);
        loginPasswordInput_->clear();
        loginPasswordInput_->setFocus();
        return;
    }

    loginPasswordInput_->clear();
    loginNameInput_->deselect();
    // 勾选则写入本机免登录令牌；不勾选则清掉旧令牌与记住的用户名
    const bool remember = rememberNameCheck_ != nullptr && rememberNameCheck_->isChecked();
    session_->setRememberAccountOptIn(remember);
    if (remember) {
        session_->rememberAccount();
    } else {
        session_->forgetRememberedAccount();
        session_->forgetUserName();
    }
    updateIdentityBanner();
    // 「👤 用户登录」页签始终进入用户端视图（若该账号同时拥有管理员身份，用户端顶部会显示
    // 紫色返回条一键切入管理控制台）；直达独立管理员工作台统一走「🛡 管理员入口」。
    emit authenticated();
}

void AuthPage::doAdminLogin() {
    if (session_ == nullptr) return;
    const QString name = adminNameInput_->text().trimmed();
    const QString password = adminPasswordInput_->text();
    clearFieldStyles();
    clearAdminError();

    if (name.isEmpty()) {
        showAdminError(QStringLiteral("请输入管理员账号"), adminNameInput_);
        return;
    }
    if (password.isEmpty()) {
        showAdminError(QStringLiteral("请输入管理员密码"), adminPasswordInput_);
        return;
    }

    // 管理员认证优先保证后端服务在线
    if (!session_->isRemoteBacked()) {
        QString bootErr;
        session_->connectLocalBackend(&bootErr);
    }

    QString error;
    int remaining = 0;
    if (!session_->login(name, password, &error, &remaining)) {
        showAdminError(error, adminPasswordInput_);
        adminPasswordInput_->clear();
        adminPasswordInput_->setFocus();
        return;
    }

    if (!session_->isAdmin()) {
        session_->logout();
        showAdminError(
            QStringLiteral("「%1」不是管理员账号，无权进入管理后台；请切换至「👤 用户登录」。").arg(name),
            adminNameInput_);
        adminPasswordInput_->clear();
        return;
    }

    adminPasswordInput_->clear();
    updateIdentityBanner();
    emit adminAuthenticated();
}

void AuthPage::doRegister() {
    if (session_ == nullptr) return;
    const QString name = registerNameInput_->text().trimmed();
    const QString password = registerPasswordInput_->text();
    const QString confirm = registerConfirmInput_->text();

    // 只清红框，不调 showLoginError，否则会把焦点抢到用户名并全选
    clearFieldStyles();
    clearRegisterError();

    if (name.isEmpty()) {
        showRegisterError(QStringLiteral("请输入用户名"), registerNameInput_);
        return;
    }
    if (password.size() < ts::UserService::kMinPasswordLength) {
        showRegisterError(
            QStringLiteral("口令至少 %1 位").arg(ts::UserService::kMinPasswordLength),
            registerPasswordInput_);
        return;
    }
    if (password != confirm) {
        showRegisterError(QStringLiteral("两次输入的口令不一致"), registerConfirmInput_);
        return;
    }
    if (session_->service()->findByName(name.toStdString()) != nullptr) {
        showRegisterError(QStringLiteral("「%1」已被占用").arg(name), registerNameInput_);
        return;
    }

    QString error;
    const int uid = session_->registerAndLogin(name, password, &error);
    if (uid < 0) {
        showRegisterError(error, registerNameInput_);
        return;
    }

    registerNameInput_->clear();
    registerPasswordInput_->clear();
    registerConfirmInput_->clear();
    const bool remember = rememberNameCheck_ != nullptr && rememberNameCheck_->isChecked();
    session_->setRememberAccountOptIn(remember);
    if (remember) {
        session_->rememberAccount();
    } else {
        session_->forgetRememberedAccount();
        session_->forgetUserName();
    }
    updateIdentityBanner();
    emit authenticated();
}

bool AuthPage::loginWith(const QString& name, const QString& password, bool remember) {
    if (loginNameInput_ == nullptr || loginPasswordInput_ == nullptr) return false;
    const bool asAdmin = (name.trimmed().compare(QStringLiteral("admin"), Qt::CaseInsensitive) == 0);
    if (asAdmin && adminNameInput_ != nullptr && adminPasswordInput_ != nullptr) {
        showAdminTab();
        adminNameInput_->setText(name);
        adminPasswordInput_->setText(password);
        doAdminLogin();
        return isLoggedIn();
    }
    showLoginTab();
    const bool priorOptIn = session_ != nullptr ? session_->rememberAccountOptIn() : true;
    if (rememberNameCheck_ != nullptr) rememberNameCheck_->setChecked(remember);
    loginNameInput_->setText(name);
    loginPasswordInput_->setText(password);
    doLogin();
    if (!remember) {
        // 演示 / 验收登录不该改变用户的「记住账号」偏好，也不该留下免登录令牌
        if (session_ != nullptr) {
            session_->forgetRememberedAccount();
            session_->setRememberAccountOptIn(priorOptIn);
        }
        if (rememberNameCheck_ != nullptr) rememberNameCheck_->setChecked(priorOptIn);
    }
    return isLoggedIn();
}

void AuthPage::focusLogin() {
    switchTab(0);
    if (loginNameInput_ != nullptr && loginNameInput_->text().trimmed().isEmpty()) {
        loginNameInput_->setFocus();
    } else if (loginPasswordInput_ != nullptr) {
        loginPasswordInput_->setFocus();
    }
}

}  // namespace travel::ui
