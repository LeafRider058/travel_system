// src/ui/ai_chat_widget.cpp
#include "ai_chat_widget.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QGridLayout>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>

#include "app_icons.h"
#include "app_theme.h"
#include "motion.h"
#include "theme.h"

namespace travel::ui {

namespace {

struct KnownSpot {
    const char* name;
    const char* city;
    double wgsLat;
    double wgsLon;
    bool isCampus;
    const char* tips;
};

const std::vector<KnownSpot>& knownSpots() {
    static const std::vector<KnownSpot> kSpots = {
        {"故宫", "北京", 39.915833, 116.390833, false,
         "需提前 7 天晚 20:00 在「故宫博物院」小程序抢票，周一闭馆；建议午门进→珍宝馆/钟表馆→神武门出登景山万春亭拍全景。"},
        {"天坛", "北京", 39.882200, 116.406600, false,
         "必买联票（含祈年殿、回音壁、圜丘），建议东门或南门入园；祈年殿下午 17:00 停止进入，周五/周六晚常有亮灯。"},
        {"颐和园", "北京", 39.999722, 116.275278, false,
         "推荐「北宫门进→苏州街→佛香阁→长廊→石舫→十七孔桥→新建宫门出」不走回头路，傍晚十七孔桥落日极出片。"},
        {"西湖", "杭州", 30.237500, 120.140833, false,
         "早 7 点前走断桥残雪与苏堤避开人流，北山街骑行配手划船游三潭印月（150元/船/小时），傍晚雷峰塔/集贤亭看日落。"},
        {"黄山", "黄山", 30.133333, 118.166667, false,
         "强烈建议「后山云谷索道上、前山玉屏索道下」省膝盖；光明顶或排云亭看日出云海，山顶昼夜温差大需备防风外套。"},
        {"九寨沟", "阿坝", 33.260000, 103.918600, false,
         "Y 字形沟谷建议早 7:30 第一批入园，直冲右沟五花海、珍珠滩、镜海（9 点前倒影最绝），下午再游左沟长海与五彩池。"},
        {"兵马俑", "西安", 34.384722, 109.273333, false,
         "「三分看七分听」，务必请馆内正规讲解员；顺序建议 1 号坑→3 号坑→2 号坑→丽山园铜车马，避开黑车与路边拉客。"},
        {"乌镇", "嘉兴", 30.745556, 120.487778, false,
         "时间有限直接去西栅！下午逛木心美术馆与染坊，夜幕降临坐摇橹船赏京杭大运河夜景；住景区内民宿可享清晨无游客静谧水乡。"},
        {"张家界", "张家界", 29.325000, 110.434000, false,
         "四日票核心路线：百龙天梯→袁家界（阿凡达悬浮山）→杨家界→天子山，第二天走金鞭溪与十里画廊，穿防滑运动鞋。"},
        {"鼓浪屿", "厦门", 24.447222, 118.067222, false,
         "船票认准「屿见厦门」官方小程序（35 元往返）；避开龙头路高价海鲜排档，推荐日光岩、菽庄花园与最美转角慢走。"},
        {"丽江古城", "丽江", 26.872222, 100.233056, false,
         "上午走大水车、木府与狮子山万古楼俯瞰全景，下午转束河或白沙古镇远眺玉龙雪山，高原紫外线极强注意防晒。"},
        {"慕田峪长城", "北京", 40.431944, 116.560278, false,
         "相比八达岭人少景美！推荐 14 号敌楼缆车上、一路攀登至 20 号好汉坡，再从 6 号敌楼滑道下山体验极佳。"},
        {"北京邮电大学", "北京", 39.961400, 116.358100, true,
         "西土城校区秋日主楼前银杏大道金黄如画，可逛校史馆、信息科技展厅与食堂特色窗口，毗邻蓟门桥地铁站交通便利。"},
        {"清华大学", "北京", 40.000278, 116.326389, true,
         "需提前 7 天在「参观清华」官方小程序免费实名预约（周一不开放），经典路线：二校门→大礼堂→水木清华→荷塘月色。"},
        {"北京大学", "北京", 39.992778, 116.310833, true,
         "需提前 7 天在「参观北大」官方小程序免费预约，核心打卡未名湖、博雅塔、百年讲堂与图书馆，下午湖畔落日极美。"},
    };
    return kSpots;
}

struct PersonaPreset {
    const char* name;
    const char* subtitle;
    const char* color;
    const char* systemRole;
};

const PersonaPreset kPersonas[4] = {
    {"全能行程规划师", "日程交通与高效串联", "#2563eb",
     "你是资深旅行行程规划师，擅长按地理位置顺路编排每日游览顺序、交通衔接、门票预约与合理体力分配。"},
    {"资深避坑美食家", "防踩雷与地道美食", "#059669",
     "你是接地气的资深旅行达人与美食家，重点揭露景区常见消费陷阱、排队避坑窍门，并推荐本地人常去的平价地道美食。"},
    {"人文历史讲解员", "古建文化与文物典故", "#d97706",
     "你是博物院级文史讲解专家，用生动易懂的语言讲述建筑形制、历史典故、必看镇馆之宝与游览观赏重点。"},
    {"摄影出片向导", "绝佳机位与黄金光线", "#7c3aed",
     "你是风光与人文旅行摄影师，重点推荐最佳拍摄机位、日出/日落黄金时间、避开人群构图技巧与穿搭色调建议。"},
};

QString formatThinkingHeaderText(bool stillThinking, int thinkingMs, int charCount, bool expanded) {
    QString dur;
    if (thinkingMs >= 100) {
        dur = QStringLiteral("%1s").arg(static_cast<double>(thinkingMs) / 1000.0, 0, 'f', 1);
    }
    const QString arrow = expanded ? QStringLiteral("收起 ▲") : QStringLiteral("展开查看 ▼");
    if (stillThinking) {
        if (!dur.isEmpty()) {
            return QStringLiteral("◈  正在深度思考 · %1 · %2 字    %3").arg(dur).arg(charCount).arg(arrow);
        }
        return QStringLiteral("◈  正在深度思考 · %1 字    %2").arg(charCount).arg(arrow);
    }
    if (!dur.isEmpty()) {
        return QStringLiteral("◈  已深度思考（用时 %1 · %2 字）    %3").arg(dur).arg(charCount).arg(arrow);
    }
    return QStringLiteral("◈  已深度思考（%1 字）    %2").arg(charCount).arg(arrow);
}

QString markdownToRichHtml(const QString& raw) {
    QString esc = raw.toHtmlEscaped();
    esc.replace(QRegularExpression(QStringLiteral("(?m)^###\\s+(.+)$")),
                QStringLiteral("<div style='font-size:14px; font-weight:800; color:#1e3a8a; margin:8px 0 3px 0;'>\\1</div>"));
    esc.replace(QRegularExpression(QStringLiteral("(?m)^##\\s+(.+)$")),
                QStringLiteral("<div style='font-size:15px; font-weight:800; color:#0f172a; margin:10px 0 4px 0;'>\\1</div>"));
    esc.replace(QRegularExpression(QStringLiteral("\\*\\*([^*]+)\\*\\*")),
                QStringLiteral("<b style='color:#0f172a;'>\\1</b>"));
    esc.replace(QRegularExpression(QStringLiteral("`([^`]+)`")),
                QStringLiteral("<span style='background:#f1f5f9; color:#1d4ed8; padding:1px 5px; font-family:Consolas,monospace;'>\\1</span>"));
    esc.replace(QRegularExpression(QStringLiteral("(?m)^[-*]\\s+")), QStringLiteral("• "));
    esc.replace(QStringLiteral("\n"), QStringLiteral("<br>"));
    // 富文本里的内联样式是换算器的盲区（它只看 QSS），这里显式过一遍。
    // 颜色都写在 style='...' 里，换算器的属性回溯认得引号分隔。
    return ThemeManager::rewriteColors(esc, ThemeManager::instance().isDark());
}

}  // namespace

AiChatWidget::AiChatWidget(QWidget* parent) : QWidget(parent) {
    ChatSession first;
    first.title = QStringLiteral("新旅行对话");
    sessions_.push_back(std::move(first));
    activeSessionIdx_ = 0;

    setupUi();
    loadInitialConfig();
    selectPersona(0);
    refreshSessionListUi();
    renderActiveSession();
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() {
        renderActiveSession();
    });
}

void AiChatWidget::setupUi() {
    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // 1. 左侧现代会话与旅行角色面板
    outer->addWidget(createLeftSidebar());

    // 2. 右侧主对话舞台
    auto* stage = new QWidget(this);
    stage->setObjectName(QStringLiteral("ChatStage"));
    stage->setStyleSheet(QStringLiteral("QWidget#ChatStage { background-color: #f4f7fb; }"));
    auto* stageLayout = new QVBoxLayout(stage);
    stageLayout->setContentsMargins(0, 0, 0, 0);
    stageLayout->setSpacing(0);

    // 2.1 极简顶部模型切换栏
    auto* headerBar = new QFrame(stage);
    headerBar->setObjectName(QStringLiteral("ChatTopBar"));
    headerBar->setFixedHeight(54);
    headerBar->setStyleSheet(QStringLiteral(
        "QFrame#ChatTopBar { background:#ffffff; border-bottom:1px solid #e2e8f0; }"));
    auto* hRow = new QHBoxLayout(headerBar);
    hRow->setContentsMargins(18, 8, 18, 8);
    hRow->setSpacing(10);

    providerCombo_ = new QComboBox(headerBar);
    for (ChatProvider prov : aigc::LlmClient::allChatProviders()) {
        providerCombo_->addItem(aigc::LlmClient::providerDisplayName(prov), static_cast<int>(prov));
    }
    providerCombo_->setMinimumWidth(190);
    providerCombo_->setMaximumWidth(250);
    hRow->addWidget(providerCombo_);

    modelCombo_ = new QComboBox(headerBar);
    modelCombo_->setEditable(true);
    modelCombo_->setMinimumWidth(205);
    modelCombo_->setMaximumWidth(275);
    if (modelCombo_->lineEdit()) modelCombo_->lineEdit()->setCursorPosition(0);
    hRow->addWidget(modelCombo_);

    topStatusPill_ = new QLabel(QStringLiteral("○ 本地模式"), headerBar);
    topStatusPill_->setStyleSheet(QStringLiteral(
        "background:#f1f5f9; color:#475569; padding:3px 10px; border-radius:10px;"
        "font-size:11px; font-weight:700;"));
    hRow->addWidget(topStatusPill_);

    QPushButton* agentModeBtn = new QPushButton(QStringLiteral("行程 Agent: 自动"), headerBar);
    agentModeBtn->setCheckable(true);
    agentModeBtn->setCursor(Qt::PointingHandCursor);
    agentModeBtn->setFixedHeight(32);
    agentModeBtn->setToolTip(QStringLiteral(
        "开启后强制由「LLM 解析约束 + 本地 C++ 路网算法」联合求解精确时刻表，一键投射地图"));
    ThemeManager::instance().setSheet(
        agentModeBtn,
        QStringLiteral(
            "QPushButton { background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe;"
            "border-radius:10px; padding:0 11px; font-size:11.5px; font-weight:700; }"
            "QPushButton:checked { background:#2563eb; color:#ffffff; border:1px solid #1d4ed8; }"
            "QPushButton:hover { border-color:#60a5fa; }"));
    connect(agentModeBtn, &QPushButton::toggled, this, [agentModeBtn](bool on) {
        agentModeBtn->setText(on ? QStringLiteral("行程 Agent: 已锁定")
                                 : QStringLiteral("行程 Agent: 自动"));
    });
    agentModeBtn_ = agentModeBtn;
    hRow->addWidget(agentModeBtn_);

    hRow->addStretch(1);

    testConnBtn_ = new QPushButton(QStringLiteral("拉取模型"), headerBar);
    testConnBtn_->setProperty("role", QStringLiteral("accent"));
    testConnBtn_->setCursor(Qt::PointingHandCursor);
    testConnBtn_->setFixedHeight(32);
    hRow->addWidget(testConnBtn_);

    drawerToggleBtn_ = new QPushButton(QStringLiteral("⚙ 设置"), headerBar);
    drawerToggleBtn_->setProperty("role", QStringLiteral("secondary"));
    drawerToggleBtn_->setCursor(Qt::PointingHandCursor);
    drawerToggleBtn_->setFixedHeight(32);
    hRow->addWidget(drawerToggleBtn_);

    stageLayout->addWidget(headerBar);

    // 2.2 可折叠 API 密钥配置抽屉（双行规整布局，默认收起）
    settingsDrawer_ = new QFrame(stage);
    settingsDrawer_->setObjectName(QStringLiteral("ApiSettingsDrawer"));
    settingsDrawer_->setStyleSheet(QStringLiteral(
        "QFrame#ApiSettingsDrawer { background:#f8fbff; border-bottom:1px solid #dbeafe; }"));
    auto* dLayout = new QVBoxLayout(settingsDrawer_);
    dLayout->setContentsMargins(18, 10, 18, 10);
    dLayout->setSpacing(8);

    auto* dGrid = new QGridLayout();
    dGrid->setHorizontalSpacing(10);
    dGrid->setVerticalSpacing(6);

    auto* urlLbl = new QLabel(QStringLiteral("接口地址"), settingsDrawer_);
    urlLbl->setStyleSheet(QStringLiteral("color:#475569; font-size:12px; font-weight:600;"));
    baseUrlInput_ = new QLineEdit(settingsDrawer_);
    baseUrlInput_->setPlaceholderText(QStringLiteral("留空使用官方默认地址，粘贴代理地址自动识别"));

    auto* keyLbl = new QLabel(QStringLiteral("API Key"), settingsDrawer_);
    keyLbl->setStyleSheet(QStringLiteral("color:#475569; font-size:12px; font-weight:600;"));
    apiKeyInput_ = new QLineEdit(settingsDrawer_);
    apiKeyInput_->setEchoMode(QLineEdit::Password);
    apiKeyInput_->setPlaceholderText(QStringLiteral("粘贴 Key 自动识别厂商；本机 WorkBuddy 免填"));

    showKeyCheck_ = new QCheckBox(QStringLiteral("显示"), settingsDrawer_);
    connect(showKeyCheck_, &QCheckBox::toggled, this, [this](bool on) {
        apiKeyInput_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });

    dGrid->addWidget(urlLbl, 0, 0);
    dGrid->addWidget(baseUrlInput_, 0, 1);
    dGrid->addWidget(keyLbl, 0, 2);
    dGrid->addWidget(apiKeyInput_, 0, 3);
    dGrid->addWidget(showKeyCheck_, 0, 4);
    dGrid->setColumnStretch(1, 2);
    dGrid->setColumnStretch(3, 3);
    dLayout->addLayout(dGrid);

    auto* dRow2 = new QHBoxLayout();
    connStatusLabel_ = new QLabel(
        QStringLiteral("粘贴 API Key 或地址会自动识别引擎，保存后与 AIGC 创作工坊共用。"),
        settingsDrawer_);
    connStatusLabel_->setWordWrap(true);
    connStatusLabel_->setStyleSheet(QStringLiteral("color:#64748b; font-size:11.5px;"));
    dRow2->addWidget(connStatusLabel_, 1);

    saveCfgBtn_ = new QPushButton(QStringLiteral("保存并同步至 AIGC"), settingsDrawer_);
    saveCfgBtn_->setProperty("role", QStringLiteral("accent"));
    saveCfgBtn_->setCursor(Qt::PointingHandCursor);
    saveCfgBtn_->setFixedHeight(28);
    dRow2->addWidget(saveCfgBtn_);
    dLayout->addLayout(dRow2);
    stageLayout->addWidget(settingsDrawer_);

    // 2.3 原生 Qt 气泡对话流区（支持居中欢迎页 + 真实头像气泡 + 一键复制 + 内联高德定位胶囊）
    chatScroll_ = new QScrollArea(stage);
    chatScroll_->setWidgetResizable(true);
    chatScroll_->setFrameShape(QFrame::NoFrame);
    chatScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    chatScroll_->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));

    chatStreamContainer_ = new QWidget();
    chatStreamContainer_->setObjectName(QStringLiteral("ChatStreamBody"));
    chatStreamContainer_->setStyleSheet(QStringLiteral("QWidget#ChatStreamBody { background: transparent; }"));
    chatStreamLayout_ = new QVBoxLayout(chatStreamContainer_);
    chatStreamLayout_->setContentsMargins(24, 20, 24, 16);
    chatStreamLayout_->setSpacing(14);

    welcomeStage_ = createWelcomeStage();
    chatStreamLayout_->addWidget(welcomeStage_);
    chatStreamLayout_->addStretch(1);

    chatScroll_->setWidget(chatStreamContainer_);
    stageLayout->addWidget(chatScroll_, 1);

    // 2.4 底部现代悬浮胶囊输入栏
    auto* composerOuter = new QWidget(stage);
    composerOuter->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* compOuterLay = new QVBoxLayout(composerOuter);
    compOuterLay->setContentsMargins(28, 6, 28, 16);
    compOuterLay->setSpacing(6);

    auto* composerBox = new QFrame(composerOuter);
    composerBox->setObjectName(QStringLiteral("FloatingComposer"));
    composerBox->setStyleSheet(QStringLiteral(
        "QFrame#FloatingComposer { background:#ffffff; border:1.5px solid #cbd5e1; border-radius:16px; }"
        "QFrame#FloatingComposer:hover { border:1.5px solid #93c5fd; }"));
    applyCardShadow(composerBox, 20, 4, 20);

    auto* boxRow = new QHBoxLayout(composerBox);
    boxRow->setContentsMargins(16, 8, 10, 8);
    boxRow->setSpacing(10);

    promptInput_ = new QLineEdit(composerBox);
    promptInput_->setPlaceholderText(QStringLiteral("向智游 AI 提问：帮我规划行程、查景点避坑、推荐美食或拍摄机位（按 Enter 发送）..."));
    promptInput_->setStyleSheet(QStringLiteral(
        "QLineEdit { border:none; background:transparent; font-size:14px; color:#0f172a; padding:6px 2px; }"));
    boxRow->addWidget(promptInput_, 1);

    sendBtn_ = new QPushButton(QStringLiteral("发送  ↑"), composerBox);
    sendBtn_->setCursor(Qt::PointingHandCursor);
    sendBtn_->setFixedHeight(38);
    sendBtn_->setMinimumWidth(92);
    sendBtn_->setStyleSheet(QStringLiteral(
        "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #2563eb, stop:1 #0284c7);"
        "color:#ffffff; border:none; border-radius:12px; font-size:13.5px; font-weight:700; padding:0 16px; }"
        "QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #3b82f6, stop:1 #0ea5e9); }"
        "QPushButton:disabled { background:#cbd5e1; color:#64748b; }"));
    boxRow->addWidget(sendBtn_);
    compOuterLay->addWidget(composerBox);

    stageLayout->addWidget(composerOuter);
    outer->addWidget(stage, 1);

    // 信号连接
    connect(providerCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AiChatWidget::onProviderChanged);
    connect(providerCombo_, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const auto prov = static_cast<ChatProvider>(providerCombo_->currentData().toInt());
        if (prov == ChatProvider::WorkBuddyLocal && testConnBtn_->isEnabled()) {
            QTimer::singleShot(0, this, &AiChatWidget::onTestConnection);
        }
    });
    connect(modelCombo_, &QComboBox::currentTextChanged, this, [this](const QString&) {
        updateSideStatusCard();
    });
    connect(testConnBtn_, &QPushButton::clicked, this, &AiChatWidget::onTestConnection);
    connect(saveCfgBtn_, &QPushButton::clicked, this, &AiChatWidget::onSaveConfig);
    connect(drawerToggleBtn_, &QPushButton::clicked, this, &AiChatWidget::onToggleSettingsDrawer);
    connect(sendBtn_, &QPushButton::clicked, this, &AiChatWidget::onSendMessage);
    connect(promptInput_, &QLineEdit::returnPressed, this, &AiChatWidget::onSendMessage);

    // 智能识别：粘贴 API Key 或修改接口地址时自动切换对应大模型厂商，并自动同步对应官方接口地址（绝不残留旧厂商 URL！）
    auto smartDetectChat = [this]() {
        ChatProvider detected = ChatProvider::GoogleGemini;
        QString reason;
        if (aigc::LlmClient::detectChatProvider(apiKeyInput_->text(), baseUrlInput_->text(), &detected, &reason)) {
            const int idx = providerCombo_->findData(static_cast<int>(detected));
            if (idx >= 0 && providerCombo_->currentIndex() != idx) {
                const QSignalBlocker b(providerCombo_);
                providerCombo_->setCurrentIndex(idx);
                modelCombo_->clear();
                modelCombo_->addItems(aigc::LlmClient::presetModels(detected));
                modelCombo_->setCurrentText(aigc::LlmClient::defaultModel(detected));
                if (aigc::LlmClient::isOfficialDefaultBaseUrl(baseUrlInput_->text())) {
                    const QSignalBlocker ub(baseUrlInput_);
                    baseUrlInput_->setText(aigc::LlmClient::defaultBaseUrl(detected));
                }
            }
            connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
            connStatusLabel_->setText(QStringLiteral("✦ 智能识别成功：") + reason);
            updateSideStatusCard();
        }
    };
    connect(apiKeyInput_, &QLineEdit::textChanged, this, smartDetectChat);
    connect(baseUrlInput_, &QLineEdit::editingFinished, this, smartDetectChat);
}

QWidget* AiChatWidget::createLeftSidebar() {
    auto* side = new QFrame(this);
    side->setObjectName(QStringLiteral("ChatLeftSide"));
    side->setFixedWidth(212);
    side->setStyleSheet(QStringLiteral(
        "QFrame#ChatLeftSide { background:#f8fafc; border-right:1px solid #e2e8f0; }"));

    auto* vbox = new QVBoxLayout(side);
    vbox->setContentsMargins(12, 14, 12, 12);
    vbox->setSpacing(10);

    // 顶部新建对话按钮
    auto* newBtn = new QPushButton(QStringLiteral("+ 新建对话"), side);
    newBtn->setCursor(Qt::PointingHandCursor);
    newBtn->setFixedHeight(36);
    newBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #2563eb, stop:1 #0284c7);"
        "color:#ffffff; border:none; border-radius:9px; font-size:13px; font-weight:700; }"
        "QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #3b82f6, stop:1 #0ea5e9); }"));
    connect(newBtn, &QPushButton::clicked, this, &AiChatWidget::onNewSession);
    vbox->addWidget(newBtn);

    // 顾问角色：紧凑 2×2 胶囊矩阵
    auto* pTitle = new QLabel(QStringLiteral("顾问角色"), side);
    pTitle->setStyleSheet(QStringLiteral("color:#64748b; font-size:11px; font-weight:700; margin-top:2px;"));
    vbox->addWidget(pTitle);

    static const char* kRoleShortNames[4] = {"行程规划", "避坑美食", "人文讲解", "摄影向导"};
    auto* pGrid = new QGridLayout();
    pGrid->setHorizontalSpacing(6);
    pGrid->setVerticalSpacing(6);
    personaButtons_.clear();
    for (int i = 0; i < 4; ++i) {
        auto* btn = new QPushButton(QString::fromUtf8(kRoleShortNames[i]), side);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(32);
        btn->setToolTip(QString::fromUtf8(kPersonas[i].name) + QStringLiteral("：") +
                        QString::fromUtf8(kPersonas[i].subtitle));
        connect(btn, &QPushButton::clicked, this, [this, i]() { selectPersona(i); });
        pGrid->addWidget(btn, i / 2, i % 2);
        personaButtons_.append(btn);
    }
    vbox->addLayout(pGrid);

    // 历史会话列表
    auto* sTitle = new QLabel(QStringLiteral("会话"), side);
    sTitle->setStyleSheet(QStringLiteral("color:#64748b; font-size:11px; font-weight:700; margin-top:4px;"));
    vbox->addWidget(sTitle);

    sessionList_ = new QListWidget(side);
    sessionList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sessionList_->setTextElideMode(Qt::ElideRight);
    sessionList_->setStyleSheet(QStringLiteral(
        "QListWidget { background:transparent; border:none; outline:none; }"
        "QListWidget::item { padding:7px 9px; border-radius:8px; color:#334155; margin-bottom:2px; font-size:12.5px; }"
        "QListWidget::item:hover { background:#e2e8f0; }"
        "QListWidget::item:selected { background:#dbeafe; color:#1d4ed8; font-weight:700; }"));
    connect(sessionList_, &QListWidget::currentRowChanged, this, &AiChatWidget::onSessionSelected);
    vbox->addWidget(sessionList_, 1);

    return side;
}

QWidget* AiChatWidget::createWelcomeStage() {
    auto* wrap = new QWidget();
    wrap->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* vbox = new QVBoxLayout(wrap);
    vbox->setContentsMargins(16, 28, 16, 12);
    vbox->setSpacing(12);
    vbox->setAlignment(Qt::AlignHCenter);

    auto* logo = new QLabel(wrap);
    logo->setPixmap(makeBrandLogoPixmap(48));
    logo->setAlignment(Qt::AlignCenter);
    vbox->addWidget(logo);

    auto* h1 = new QLabel(QStringLiteral("今天想去哪里探索？"), wrap);
    h1->setAlignment(Qt::AlignCenter);
    h1->setStyleSheet(QStringLiteral("font-size:24px; font-weight:800; color:%1;"
                                    "background:transparent;")
                         .arg(QString::fromUtf8(ink::kTitle)));
    vbox->addWidget(h1);

    auto* sub = new QLabel(
        QStringLiteral("支持 18 家主流大模型与本机 WorkBuddy · 自动识别景点并一键高德定位"), wrap);
    sub->setAlignment(Qt::AlignCenter);
    sub->setWordWrap(true);
    sub->setStyleSheet(QStringLiteral("font-size:12.5px; color:%1; background:transparent;")
                           .arg(QString::fromUtf8(ink::kMuted)));
    vbox->addWidget(sub);
    vbox->addSpacing(8);

    // 2×2 响应式引导提问卡片
    auto* gridWrap = new QWidget(wrap);
    gridWrap->setMinimumWidth(580);
    gridWrap->setMaximumWidth(740);
    gridWrap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto* grid = new QGridLayout(gridWrap);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(10);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);

    struct StarterCard {
        const char* title;
        const char* desc;
        const char* accent;
        const char* prompt;
    };
    static const StarterCard kStarters[4] = {
        {"[Agent] 西湖 2.5 小时电瓶车+午餐", "LLM 约束解析 + 本地 OPTW 精确求解，一键投射地图",
         "#2563eb", "明天9:00在西湖出发，只有2.5小时，用混合交通电瓶车避峰游览，中途安排吃午饭"},
        {"[Agent] 北邮 90 分钟骑行打卡", "校园自行车混合最短时间，实算时刻表与双算法对比",
         "#059669", "下午2点从北邮出发，只有90分钟，骑车逛图书馆和体育馆顺便找咖啡馆"},
        {"黄山 · 九寨沟 · 张家界对比", "结合季节风光、体力难度与摄影出片率",
         "#d97706", "对比推荐黄山、九寨沟和张家界的最佳游览路线"},
        {"故宫 + 天坛 + 颐和园 2 日游", "串联北京中轴与皇家园林，附预约建议",
         "#7c3aed", "帮我规划北京故宫+天坛+颐和园2日精华游"},
    };

    for (int i = 0; i < 4; ++i) {
        auto* card = new QPushButton(gridWrap);
        card->setObjectName(QStringLiteral("StarterCardBtn"));
        card->setCursor(Qt::PointingHandCursor);
        card->setMinimumSize(280, 72);
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        card->setStyleSheet(QStringLiteral(
            "QPushButton#StarterCardBtn { background:#FFFFFF; border:1px solid %1;"
            "border-radius:12px; text-align:left; padding:0px; min-height:72px; }"
            "QPushButton#StarterCardBtn:hover { background:#FBFDFF; border:1px solid #C4D5F4; }")
                                .arg(QString::fromUtf8(line::kHair)));
        applySoftShadow(card);

        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(14, 10, 14, 10);
        cl->setSpacing(3);
        auto* titleRow = new QHBoxLayout();
        titleRow->setSpacing(6);
        auto* dot = new QLabel(card);
        dot->setFixedSize(6, 6);
        dot->setStyleSheet(QStringLiteral("background:%1; border-radius:3px;")
                               .arg(QString::fromUtf8(kStarters[i].accent)));
        titleRow->addWidget(dot, 0, Qt::AlignVCenter);
        auto* t1 = new QLabel(QString::fromUtf8(kStarters[i].title), card);
        t1->setStyleSheet(QStringLiteral("font-size:13px; font-weight:700; color:%1;"
                                        "background:transparent;")
                              .arg(QString::fromUtf8(ink::kTitle)));
        titleRow->addWidget(t1, 1);
        auto* t2 = new QLabel(QString::fromUtf8(kStarters[i].desc), card);
        t2->setStyleSheet(QStringLiteral("font-size:11.5px; color:%1; background:transparent;")
                              .arg(QString::fromUtf8(ink::kMuted)));
        cl->addLayout(titleRow);
        cl->addWidget(t2);

        const QString promptStr = QString::fromUtf8(kStarters[i].prompt);
        connect(card, &QPushButton::clicked, this, [this, promptStr]() {
            promptInput_->setText(promptStr);
            onSendMessage();
        });
        grid->addWidget(card, i / 2, i % 2);
    }
    vbox->addWidget(gridWrap, 0, Qt::AlignHCenter);
    return wrap;
}

void AiChatWidget::selectPersona(int idx) {
    if (idx < 0 || idx >= personaButtons_.size()) return;
    activePersona_ = idx;
    if (activeSessionIdx_ >= 0 && activeSessionIdx_ < static_cast<int>(sessions_.size())) {
        sessions_[static_cast<size_t>(activeSessionIdx_)].personaIndex = idx;
    }
    for (int i = 0; i < personaButtons_.size(); ++i) {
        const bool active = (i == idx);
        personaButtons_[i]->setStyleSheet(
            active ? QStringLiteral(
                         "QPushButton { background:%1; color:%2; border:1.5px solid %2;"
                         "border-radius:8px; font-size:12px; font-weight:700; }")
                         .arg(QString::fromUtf8(brand::kSoft), QString::fromUtf8(brand::kMain))
                   : QStringLiteral(
                         "QPushButton { background:#FFFFFF; color:#334155; border:1px solid %1;"
                         "border-radius:8px; font-size:12px; font-weight:600; }"
                         "QPushButton:hover { background:#F5F9FF; border-color:#C4D5F4; }")
                         .arg(QString::fromUtf8(line::kHair)));
    }
}

void AiChatWidget::loadInitialConfig() {
    const auto cfg = aigc::LlmClient::loadSavedConfig();
    const int idx = providerCombo_->findData(static_cast<int>(cfg.provider));
    {
        const QSignalBlocker blocker(providerCombo_);
        if (idx >= 0) providerCombo_->setCurrentIndex(idx);
    }
    onProviderChanged(providerCombo_->currentIndex());

    if (!cfg.apiBaseUrl.empty()) {
        baseUrlInput_->setText(QString::fromStdString(cfg.apiBaseUrl));
    }
    if (!cfg.modelName.empty()) {
        const QString m = QString::fromStdString(cfg.modelName);
        if (modelCombo_->findText(m) < 0) modelCombo_->insertItem(0, m);
        modelCombo_->setCurrentText(m);
    }
    if (!cfg.apiKey.empty()) {
        const QSignalBlocker kb(apiKeyInput_);
        apiKeyInput_->setText(QString::fromStdString(cfg.apiKey));
        // 已有保存密钥时自动收起设置抽屉，让 90% 画面留给纯净现代对话！
        settingsDrawer_->setVisible(false);
    } else {
        // 首次使用未填 Key 时默认收起或半开：默认收起保持界面极简高级，顶部按钮清晰引导一键展开！
        settingsDrawer_->setVisible(false);
    }
    updateSideStatusCard();
}

void AiChatWidget::updateSideStatusCard() {
    const auto prov = static_cast<ChatProvider>(providerCombo_->currentData().toInt());
    const bool ready = !aigc::LlmClient::providerRequiresApiKey(prov) || !apiKeyInput_->text().trimmed().isEmpty();

    if (topStatusPill_) {
        if (ready) {
            topStatusPill_->setText(QStringLiteral("● 就绪"));
            topStatusPill_->setStyleSheet(QStringLiteral(
                "background:#d1fae5; color:#047857; padding:3px 10px; border-radius:10px;"
                "font-size:11px; font-weight:700;"));
        } else {
            topStatusPill_->setText(QStringLiteral("○ 本地模式"));
            topStatusPill_->setStyleSheet(QStringLiteral(
                "background:#f1f5f9; color:#475569; padding:3px 10px; border-radius:10px;"
                "font-size:11px; font-weight:700;"));
        }
    }
}

void AiChatWidget::onProviderChanged(int) {
    const auto prov = static_cast<ChatProvider>(providerCombo_->currentData().toInt());
    baseUrlInput_->setText(aigc::LlmClient::defaultBaseUrl(prov));
    modelCombo_->clear();
    modelCombo_->addItems(aigc::LlmClient::presetModels(prov));
    modelCombo_->setCurrentText(aigc::LlmClient::defaultModel(prov));
    if (modelCombo_->lineEdit()) modelCombo_->lineEdit()->setCursorPosition(0);
    if (prov == ChatProvider::OllamaLocal) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("本地 Ollama 无需 API Key，直接点击「测试 / 拉取模型」或发消息"));
    } else if (prov == ChatProvider::WorkBuddyLocal) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("本机 WorkBuddy 接入层免填 Key（自动在后台启动反代，无需手动开终端）"));
    } else if (prov == ChatProvider::GoogleGemini) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("填入 Google Gemini API Key（AIza...），免费层推荐 gemini-3.5-flash-lite"));
    } else if (prov == ChatProvider::AnthropicClaude) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("填入 Anthropic Claude API Key（sk-ant-...），原生 /v1/messages 协议"));
    } else {
        apiKeyInput_->setPlaceholderText(QStringLiteral("填入 %1 API Key（粘贴即可自动识别）")
                                             .arg(aigc::LlmClient::providerDisplayName(prov)));
    }
    updateSideStatusCard();
}

aigc::ChatEndpointConfig AiChatWidget::currentConfig() const {
    aigc::ChatEndpointConfig cfg;
    cfg.provider = static_cast<ChatProvider>(providerCombo_->currentData().toInt());
    cfg.apiBaseUrl = baseUrlInput_->text().trimmed().toStdString();
    cfg.modelName = modelCombo_->currentText().trimmed().toStdString();
    cfg.apiKey = apiKeyInput_->text().trimmed().toStdString();
    cfg.imageModelName = (cfg.provider == ChatProvider::GoogleGemini) ? "gemini-2.5-flash-image" : "";
    return cfg;
}

void AiChatWidget::onToggleSettingsDrawer() {
    const bool open = settingsDrawer_->isHidden();
    motion::setExpanded(settingsDrawer_, open);
    drawerToggleBtn_->setText(open ? QStringLiteral("收起设置")
                                   : QStringLiteral("⚙ 设置"));
}

void AiChatWidget::onTestConnection() {
    auto cfg = currentConfig();
    if (aigc::LlmClient::providerRequiresApiKey(cfg.provider) && cfg.apiKey.empty()) {
        motion::setExpanded(settingsDrawer_, true);
        drawerToggleBtn_->setText(QStringLiteral("收起密钥面板"));
        apiKeyInput_->setFocus();
    }
    testConnBtn_->setEnabled(false);
    connStatusLabel_->setStyleSheet(QStringLiteral("color:#2563eb; font-weight:600; font-size:12px;"));
    if (cfg.provider == ChatProvider::WorkBuddyLocal) {
        connStatusLabel_->setText(
            QStringLiteral("正在自动启动/连接本机 WorkBuddy 接入层（%1）并拉取模型...").arg(baseUrlInput_->text().trimmed()));
        topStatusPill_->setText(QStringLiteral("◌ 正在启动 WorkBuddy..."));
        topStatusPill_->setStyleSheet(QStringLiteral(
            "background:#dbeafe; color:#1d4ed8; padding:4px 11px; border-radius:11px;"
            "font-size:11.5px; font-weight:700;"));
    } else {
        connStatusLabel_->setText(QStringLiteral("正在连接 %1 并拉取可用模型...").arg(baseUrlInput_->text().trimmed()));
    }
    QCoreApplication::processEvents();

    const auto res = aigc::LlmClient::testConnectionAndListModels(cfg);
    testConnBtn_->setEnabled(true);

    if (res.ok) {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✔ ") + res.message);
        if (!res.models.isEmpty()) {
            const QString prev = modelCombo_->currentText().trimmed();
            modelCombo_->clear();
            modelCombo_->addItems(res.models);
            if (!prev.isEmpty() && res.models.contains(prev)) {
                modelCombo_->setCurrentText(prev);
            }
        }
        updateSideStatusCard();
        if (cfg.provider == ChatProvider::WorkBuddyLocal) {
            topStatusPill_->setText(QStringLiteral("● WorkBuddy · %1 模型").arg(res.models.size()));
        } else {
            topStatusPill_->setText(QStringLiteral("● 在线 · %1 ms").arg(res.elapsedMs));
        }
        topStatusPill_->setStyleSheet(QStringLiteral(
            "background:#d1fae5; color:#047857; padding:4px 11px; border-radius:11px;"
            "font-size:11.5px; font-weight:700;"));
    } else {
        motion::setExpanded(settingsDrawer_, true);
        drawerToggleBtn_->setText(QStringLiteral("收起密钥面板"));
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✖ 连接失败：%1").arg(res.message));
        updateSideStatusCard();
    }
}

void AiChatWidget::onSaveConfig() {
    auto cfg = currentConfig();
    if (aigc::LlmClient::saveConfigToLocal(cfg)) {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(
            QStringLiteral("✔ 已保存至本地 config/secrets.json（已忽略入库），AIGC 动画模块已自动同步该密钥！"));
        updateSideStatusCard();
        emit apiConfigSaved();
    } else {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✖ 保存 config/secrets.json 失败，请检查权限。"));
    }
}

void AiChatWidget::refreshSessionListUi() {
    if (!sessionList_) return;
    const QSignalBlocker blocker(sessionList_);
    sessionList_->clear();
    for (const auto& s : sessions_) {
        sessionList_->addItem(s.title);
    }
    if (activeSessionIdx_ >= 0 && activeSessionIdx_ < sessionList_->count()) {
        sessionList_->setCurrentRow(activeSessionIdx_);
    }
}

void AiChatWidget::onNewSession() {
    if (streaming_) {
        if (stream_ != nullptr) stream_->cancel();
        setBusyState(false);
    }
    ChatSession s;
    s.title = QStringLiteral("新旅行对话 %1").arg(sessions_.size() + 1);
    s.personaIndex = activePersona_;
    sessions_.push_back(std::move(s));
    activeSessionIdx_ = static_cast<int>(sessions_.size()) - 1;
    refreshSessionListUi();
    renderActiveSession();
    promptInput_->setFocus();
}

void AiChatWidget::onSessionSelected(int row) {
    if (row < 0 || row >= static_cast<int>(sessions_.size()) || row == activeSessionIdx_) return;
    // 切走就停止生成：流式回调是按当前 activeSessionIdx_ 落盘的，
    // 不拦会把回复写进用户已经切走的那个会话。
    if (streaming_) {
        if (stream_ != nullptr) stream_->cancel();
        setBusyState(false);
    }
    activeSessionIdx_ = row;
    selectPersona(sessions_[static_cast<size_t>(row)].personaIndex);
    renderActiveSession();
}

void AiChatWidget::renderActiveSession() {
    // 清理现有消息气泡（保留 welcomeStage_ 与底部 stretch）
    for (int i = chatStreamLayout_->count() - 1; i >= 0; --i) {
        QLayoutItem* item = chatStreamLayout_->itemAt(i);
        if (!item) continue;
        QWidget* w = item->widget();
        if (w && w != welcomeStage_) {
            chatStreamLayout_->removeWidget(w);
            w->deleteLater();
        }
    }

    // 气泡已全部拆掉，句柄必须同时置空——否则流式回调会去改一个已销毁的 QLabel
    streamBubble_ = BubbleHandles{};

    const auto& sess = sessions_[static_cast<size_t>(activeSessionIdx_)];
    welcomeStage_->setVisible(sess.bubbles.empty());
    for (int i = 0; i < static_cast<int>(sess.bubbles.size()); ++i) {
        appendBubbleWidget(sess.bubbles[static_cast<size_t>(i)], i);
    }
    scrollToBottom();
}

AiChatWidget::BubbleHandles AiChatWidget::appendBubbleWidget(const ChatBubbleRecord& rec,
                                                             int sessionBubbleIndex) {
    welcomeStage_->setVisible(false);

    BubbleHandles handles;
    auto* rowWidget = new QWidget(chatStreamContainer_);
    handles.row = rowWidget;
    rowWidget->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* rowLay = new QHBoxLayout(rowWidget);
    rowLay->setContentsMargins(0, 0, 0, 0);
    rowLay->setSpacing(10);

    if (rec.role == QStringLiteral("user")) {
        rowLay->addStretch(1);

        auto* bubble = new QFrame(rowWidget);
        bubble->setObjectName(QStringLiteral("UserMsgBubble"));
        bubble->setMaximumWidth(640);
        bubble->setStyleSheet(QStringLiteral(
            "QFrame#UserMsgBubble { background:qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #2563eb, stop:1 #1d4ed8);"
            "border-radius:16px; border-top-right-radius:4px; border:none; }"));
        applyCardShadow(bubble, 14, 3, 22);

        auto* bl = new QVBoxLayout(bubble);
        bl->setContentsMargins(16, 11, 16, 11);
        bl->setSpacing(4);
        auto* txt = new QLabel(rec.content, bubble);
        txt->setWordWrap(rec.content.size() > 36);
        txt->setTextInteractionFlags(Qt::TextSelectableByMouse);
        txt->setStyleSheet(QStringLiteral("color:#ffffff; font-size:13.5px; line-height:1.5;"));
        bl->addWidget(txt);

        auto* ts = new QLabel(rec.timeText, bubble);
        ts->setAlignment(Qt::AlignRight);
        ts->setStyleSheet(QStringLiteral("color:rgba(219,234,254,0.85); font-size:10.5px;"));
        bl->addWidget(ts);
        rowLay->addWidget(bubble);

        auto* avatar = new QLabel(QStringLiteral("我"), rowWidget);
        avatar->setFixedSize(34, 34);
        avatar->setAlignment(Qt::AlignCenter);
        avatar->setStyleSheet(QStringLiteral(
            "background:#0f172a; color:#ffffff; border-radius:17px; font-size:13px; font-weight:800;"));
        rowLay->addWidget(avatar, 0, Qt::AlignTop);
    } else {
        const bool isErr = (rec.role == QStringLiteral("error"));

        auto* avatar = new QLabel(isErr ? QStringLiteral("!") : QStringLiteral("✦"), rowWidget);
        avatar->setFixedSize(34, 34);
        avatar->setAlignment(Qt::AlignCenter);
        avatar->setStyleSheet(
            isErr ? QStringLiteral("background:#dc2626; color:#ffffff; border-radius:17px; font-size:15px; font-weight:800;")
                  : QStringLiteral("background:qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #2563eb, stop:1 #06b6d4);"
                                   "color:#ffffff; border-radius:17px; font-size:15px; font-weight:800;"));
        rowLay->addWidget(avatar, 0, Qt::AlignTop);

        auto* card = new QFrame(rowWidget);
        card->setObjectName(isErr ? QStringLiteral("ErrMsgBubble") : QStringLiteral("AiMsgBubble"));
        card->setMaximumWidth(780);
        card->setStyleSheet(
            isErr ? QStringLiteral("QFrame#ErrMsgBubble { background:#fff5f5; border:1px solid #fecaca;"
                                   "border-left:4px solid #dc2626; border-radius:14px; }")
                  : QStringLiteral("QFrame#AiMsgBubble { background:#ffffff; border:1px solid #e2e8f0;"
                                   "border-radius:16px; border-top-left-radius:4px; }"));
        applyCardShadow(card, 16, 3, 14);

        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(16, 12, 16, 12);
        cl->setSpacing(8);

        // 顶部模型标签与时间
        auto* metaRow = new QHBoxLayout();
        auto* badge = new QLabel(rec.badgeText, card);
        badge->setStyleSheet(
            isErr ? QStringLiteral("color:#b91c1c; font-size:12px; font-weight:700;")
                  : QStringLiteral("background:#eff6ff; color:#1d4ed8; padding:2px 9px; border-radius:8px;"
                                   "font-size:11.5px; font-weight:700;"));
        handles.badge = badge;
        auto* ts = new QLabel(rec.timeText, card);
        ts->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:11px;"));
        metaRow->addWidget(badge);
        metaRow->addStretch(1);
        metaRow->addWidget(ts);
        cl->addLayout(metaRow);

        // 独立「深度思考过程」可折叠面板（与正式回答正文分层，支持流式思考与历史回看）
        if (!isErr && (!rec.thinkingContent.isEmpty() || rec.isStreaming)) {
            auto* thinkBox = new QFrame(card);
            thinkBox->setObjectName(QStringLiteral("ThinkingBox"));
            ThemeManager::instance().setSheet(
                thinkBox,
                QStringLiteral(
                    "QFrame#ThinkingBox { background:#f8fafc; border:1px solid #e2e8f0;"
                    "border-left:3px solid #6366f1; border-radius:10px; }"));
            auto* tl = new QVBoxLayout(thinkBox);
            tl->setContentsMargins(10, 6, 10, 8);
            tl->setSpacing(6);

            const bool initExpanded = rec.isStreaming ? true : rec.thinkingExpanded;
            auto* toggleBtn = new QPushButton(
                formatThinkingHeaderText(rec.isStreaming && rec.content.isEmpty(),
                                         rec.thinkingMs,
                                         rec.thinkingContent.size(),
                                         initExpanded),
                thinkBox);
            toggleBtn->setCursor(Qt::PointingHandCursor);
            toggleBtn->setFlat(true);
            ThemeManager::instance().setSheet(
                toggleBtn,
                QStringLiteral(
                    "QPushButton { background:transparent; border:none; text-align:left;"
                    "color:#4f46e5; font-size:12px; font-weight:700; padding:2px 2px; }"
                    "QPushButton:hover { color:#3730a3; }"));
            tl->addWidget(toggleBtn);

            auto* thinkBody = new QLabel(thinkBox);
            thinkBody->setWordWrap(true);
            thinkBody->setTextInteractionFlags(Qt::TextSelectableByMouse);
            if (rec.isStreaming) {
                thinkBody->setTextFormat(Qt::PlainText);
                thinkBody->setText(rec.thinkingContent);
            } else {
                thinkBody->setTextFormat(Qt::RichText);
                thinkBody->setText(markdownToRichHtml(rec.thinkingContent));
            }
            ThemeManager::instance().setSheet(
                thinkBody,
                QStringLiteral(
                    "QLabel { color:#64748b; font-size:12.5px; line-height:1.55;"
                    "border-top:1px solid #e2e8f0; padding-top:6px; background:transparent; }"));
            thinkBody->setVisible(initExpanded);
            tl->addWidget(thinkBody);

            // 流式气泡在尚未收到思考 token 前先隐藏思考框，避免普通非思考模型多出空栏
            thinkBox->setVisible(!rec.thinkingContent.isEmpty());

            const bool isStreamBubble = rec.isStreaming;
            const int capturedThinkingMs = rec.thinkingMs;
            const int capturedChars = rec.thinkingContent.size();
            connect(toggleBtn, &QPushButton::clicked, this,
                    [this, thinkBody, toggleBtn, isStreamBubble, sessionBubbleIndex,
                     capturedThinkingMs, capturedChars]() {
                        const bool nextOpen = !thinkBody->isVisible();
                        thinkBody->setVisible(nextOpen);
                        if (isStreamBubble) {
                            streamThinkingUserToggled_ = true;
                            updateStreamThinkingHeader(streamingText_.isEmpty());
                        } else {
                            toggleBtn->setText(formatThinkingHeaderText(
                                false, capturedThinkingMs, capturedChars, nextOpen));
                            if (activeSessionIdx_ >= 0 &&
                                activeSessionIdx_ < static_cast<int>(sessions_.size()) &&
                                sessionBubbleIndex >= 0 &&
                                sessionBubbleIndex < static_cast<int>(
                                    sessions_[static_cast<size_t>(activeSessionIdx_)].bubbles.size())) {
                                sessions_[static_cast<size_t>(activeSessionIdx_)]
                                    .bubbles[static_cast<size_t>(sessionBubbleIndex)]
                                    .thinkingExpanded = nextOpen;
                            }
                        }
                    });

            handles.thinkingBox = thinkBox;
            handles.thinkingToggle = toggleBtn;
            handles.thinkingBody = thinkBody;
            cl->addWidget(thinkBox);
        }

        // 富文本正式回答正文
        auto* bodyLbl = new QLabel(markdownToRichHtml(rec.content), card);
        handles.body = bodyLbl;
        bodyLbl->setWordWrap(true);
        bodyLbl->setTextFormat(Qt::RichText);
        bodyLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        bodyLbl->setStyleSheet(
            isErr ? QStringLiteral("color:#7f1d1d; font-size:13px;")
                  : QStringLiteral("color:#1e293b; font-size:13.5px;"));
        if (rec.isStreaming && rec.content.isEmpty()) {
            bodyLbl->setVisible(false);
        }
        cl->addWidget(bodyLbl);

        // 底部交互条：复制 + 一键切免费模型（429 时）+ 内联高德景点定位胶囊
        auto* actRow = new QHBoxLayout();
        actRow->setSpacing(8);

        if (isErr && rec.isQuotaZero) {
            auto* switchFreeBtn = new QPushButton(QStringLiteral("一键切换免费模型 gemini-3.5-flash-lite"), card);
            switchFreeBtn->setProperty("role", QStringLiteral("accent"));
            switchFreeBtn->setCursor(Qt::PointingHandCursor);
            switchFreeBtn->setFixedHeight(30);
            connect(switchFreeBtn, &QPushButton::clicked, this, [this]() {
                const int idx = providerCombo_->findData(static_cast<int>(ChatProvider::GoogleGemini));
                if (idx >= 0) providerCombo_->setCurrentIndex(idx);
                modelCombo_->setCurrentText(QStringLiteral("gemini-3.5-flash-lite"));
                updateSideStatusCard();
                connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
                connStatusLabel_->setText(QStringLiteral("✔ 已切换至免费层可用模型 gemini-3.5-flash-lite，可直接重新发送！"));
            });
            actRow->addWidget(switchFreeBtn);
        }

        if (!isErr) {
            if (rec.hasAgentPlan && rec.agentPlan.siteIndex >= 0) {
                auto* projectBtn = new QPushButton(QStringLiteral("一键投射到实景地图导航 ->"), card);
                projectBtn->setCursor(Qt::PointingHandCursor);
                projectBtn->setFixedHeight(30);
                ThemeManager::instance().setSheet(
                    projectBtn,
                    QStringLiteral(
                        "QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                        " stop:0 #2563eb, stop:1 #0891b2); color:#ffffff; border:none;"
                        "border-radius:10px; padding:0 13px; font-size:12px; font-weight:700; }"
                        "QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                        " stop:0 #1d4ed8, stop:1 #0e7490); }"));
                const AgentMapProjection projCopy = rec.agentPlan;
                connect(projectBtn, &QPushButton::clicked, this, [this, projCopy]() {
                    emit applyAgentPlanRequested(projCopy);
                });
                actRow->addWidget(projectBtn);
            }

            auto* copyBtn = new QPushButton(QStringLiteral("复制回复"), card);
            copyBtn->setProperty("role", QStringLiteral("secondary"));
            copyBtn->setCursor(Qt::PointingHandCursor);
            copyBtn->setFixedHeight(28);
            copyBtn->setStyleSheet(QStringLiteral(
                "QPushButton { background:#f8fafc; color:#475569; border:1px solid #e2e8f0;"
                "border-radius:8px; padding:0 10px; font-size:11.5px; font-weight:600; }"
                "QPushButton:hover { background:#eff6ff; color:#1d4ed8; border-color:#93c5fd; }"));
            const QString rawCopy = rec.content;
            connect(copyBtn, &QPushButton::clicked, this, [copyBtn, rawCopy]() {
                if (auto* cb = QApplication::clipboard()) cb->setText(rawCopy);
                copyBtn->setText(QStringLiteral("✔ 已复制"));
                QTimer::singleShot(1400, copyBtn, [copyBtn]() { copyBtn->setText(QStringLiteral("复制回复")); });
            });
            actRow->addWidget(copyBtn);

            int spotCount = 0;
            for (const auto& sp : knownSpots()) {
                const QString sName = QString::fromUtf8(sp.name);
                if (rec.content.contains(sName)) {
                    const QString city = QString::fromUtf8(sp.city);
                    const double lat = sp.wgsLat;
                    const double lon = sp.wgsLon;
                    const bool isCampus = sp.isCampus;
                    auto* chip = new QPushButton(QStringLiteral("★ 定位 %1 →").arg(sName), card);
                    chip->setCursor(Qt::PointingHandCursor);
                    chip->setFixedHeight(28);
                    chip->setStyleSheet(QStringLiteral(
                        "QPushButton { background:#ecfdf5; color:#047857; border:1px solid #6ee7b7;"
                        "border-radius:14px; padding:0 11px; font-size:11.5px; font-weight:700; }"
                        "QPushButton:hover { background:#10b981; color:#ffffff; border-color:#059669; }"));
                    connect(chip, &QPushButton::clicked, this, [this, sName, city, lat, lon, isCampus]() {
                        emit navigateToSpotRequested(sName, city, lat, lon, isCampus);
                    });
                    actRow->addWidget(chip);
                    if (++spotCount >= 4) break;
                }
            }
        }
        actRow->addStretch(1);
        cl->addLayout(actRow);

        rowLay->addWidget(card, 1);
        rowLay->addStretch(0);
    }

    // 插在底部 stretch 之前
    const int insertPos = std::max(0, chatStreamLayout_->count() - 1);
    chatStreamLayout_->insertWidget(insertPos, rowWidget);
    scrollToBottom();
    return handles;
}

void AiChatWidget::scrollToBottom() {
    QTimer::singleShot(25, this, [this]() {
        if (chatScroll_ && chatScroll_->verticalScrollBar()) {
            chatScroll_->verticalScrollBar()->setValue(chatScroll_->verticalScrollBar()->maximum());
        }
    });
}

QString AiChatWidget::buildSystemPromptWithContext(const QString& userPrompt) const {
    const PersonaPreset& persona = kPersonas[std::clamp(activePersona_, 0, 3)];
    QString sys = QStringLiteral("你是「智游 · TravelAI」个性化旅游系统的AI顾问。%1\n"
                                 "请用结构清晰、实用精炼的中文回答（可适当用 ### 小标题与 **加粗** 要点）。\n"
                                 "以下是系统内可一键在高德实景地图精准定位的相关景点参考数据：\n")
                      .arg(QString::fromUtf8(persona.systemRole));
    int matched = 0;
    for (const auto& sp : knownSpots()) {
        const QString name = QString::fromUtf8(sp.name);
        const QString city = QString::fromUtf8(sp.city);
        if (userPrompt.contains(name) || userPrompt.contains(city)) {
            sys += QStringLiteral("- %1（%2，GPS %3°N, %4°E）：%5\n")
                       .arg(name, city)
                       .arg(sp.wgsLat, 0, 'f', 4)
                       .arg(sp.wgsLon, 0, 'f', 4)
                       .arg(QString::fromUtf8(sp.tips));
            ++matched;
        }
    }
    if (matched == 0) {
        sys += QStringLiteral("（系统内置全国 459 个真实景点目录与高德平面/卫星实景路网导航。）\n");
    }
    const bool useAgent = (agentModeBtn_ != nullptr && agentModeBtn_->isChecked()) ||
                          ts::ItineraryAgent::looksLikeItineraryRequest(userPrompt.toStdString());
    if (useAgent) {
        sys += QString::fromStdString(ts::ItineraryAgent::buildAgentSchemaPromptHint());
        const int sid = ts::ItineraryAgent::resolveSiteIndex(userPrompt.toStdString());
        if (sid >= 0) {
            sys += QString::fromStdString(ts::ItineraryAgent::buildSiteLandmarkPromptHint(sid, 18));
        }
    }
    return sys;
}

QString AiChatWidget::buildLocalGroundedReply(const QString& userPrompt) const {
    QStringList matchedBlocks;
    for (const auto& sp : knownSpots()) {
        const QString name = QString::fromUtf8(sp.name);
        if (userPrompt.contains(name)) {
            matchedBlocks.append(QStringLiteral("### %1（%2）\n- %3")
                                     .arg(name, QString::fromUtf8(sp.city), QString::fromUtf8(sp.tips)));
        }
    }
    if (matchedBlocks.isEmpty()) {
        for (const auto& sp : knownSpots()) {
            const QString city = QString::fromUtf8(sp.city);
            if (userPrompt.contains(city)) {
                matchedBlocks.append(QStringLiteral("### %1（%2）\n- %3")
                                         .arg(QString::fromUtf8(sp.name), city, QString::fromUtf8(sp.tips)));
            }
        }
    }
    if (!matchedBlocks.isEmpty()) {
        return QStringLiteral(
                   "%1\n\n"
                   "**操作建议：** 点击本卡片底部的绿色定位胶囊即可直达高德实景地图；点右上角 **「⚙ 接口与密钥」** 填入 Gemini / DeepSeek 等 API Key 即可开启真实云端大模型深度定制。")
            .arg(matchedBlocks.join(QStringLiteral("\n\n")));
    }
    return QStringLiteral(
        "### 当前处于本地真实攻略库预览模式\n"
        "您可以点击右上角 **「⚙ 接口与密钥」** 粘贴 **Google Gemini（免费层推荐 `gemini-3.5-flash-lite`）**、**DeepSeek**、**通义千问**、**智谱 GLM** 或开启 **本地 Ollama**，即可启用全能云端对话。\n\n"
        "也可以先直接提问包含 **故宫、天坛、颐和园、西湖、黄山、九寨沟、兵马俑、乌镇、张家界、北邮、清华、北大** 的路线，体验对话联动高德实景定位。");
}

void AiChatWidget::onSendMessage() {
    // 生成中时这个按钮就是「停止」：点它会断开连接，已经出来的内容留在屏幕上。
    if (streaming_) {
        if (stream_ != nullptr) stream_->cancel();
        setBusyState(false);
        // 把已经收到的思考和正文都保留下来，不丢用户已经看到的内容
        const int idx = activeSessionIdx_;
        if (idx >= 0 && idx < static_cast<int>(sessions_.size()) &&
            (!streamingText_.trimmed().isEmpty() || !streamingThinking_.trimmed().isEmpty())) {
            auto& sess = sessions_[static_cast<size_t>(idx)];
            ChatBubbleRecord partial;
            partial.role = QStringLiteral("assistant");
            partial.badgeText = QStringLiteral("已停止生成 · %1 字")
                                    .arg(streamingText_.size());
            partial.timeText = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
            partial.thinkingContent = streamingThinking_.trimmed();
            partial.thinkingMs = (stream_ != nullptr) ? stream_->thinkingElapsedMs() : 0;
            partial.thinkingExpanded = streamingText_.trimmed().isEmpty();
            partial.content = streamingText_.trimmed().isEmpty()
                                  ? QStringLiteral("_（在思考阶段已手动停止，未生成正文）_")
                                  : (streamingText_ + QStringLiteral("\n\n_（已手动停止）_"));
            if (!streamingText_.trimmed().isEmpty()) {
                sess.history.push_back({"assistant", streamingText_.toStdString()});
            }
            sess.bubbles.push_back(partial);
            discardStreamingBubble();
            appendBubbleWidget(partial, static_cast<int>(sess.bubbles.size()) - 1);
        } else {
            discardStreamingBubble();
        }
        return;
    }

    const QString text = promptInput_->text().trimmed();
    if (text.isEmpty()) return;
    promptInput_->clear();

    auto& sess = sessions_[static_cast<size_t>(activeSessionIdx_)];
    if (sess.bubbles.empty()) {
        sess.title = (text.size() > 14) ? (text.left(14) + QStringLiteral("…")) : text;
        refreshSessionListUi();
    }

    const QString nowStr = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    ChatBubbleRecord userRec;
    userRec.role = QStringLiteral("user");
    userRec.timeText = nowStr;
    userRec.content = text;
    sess.bubbles.push_back(userRec);
    sess.history.push_back({"user", text.toStdString()});
    if (sess.history.size() > 16) {
        sess.history.erase(sess.history.begin(), sess.history.begin() + 2);
    }
    appendBubbleWidget(userRec);

    auto cfg = currentConfig();
    const bool forceAgent = (agentModeBtn_ != nullptr && agentModeBtn_->isChecked());
    const bool wantAgent = forceAgent ||
                           ts::ItineraryAgent::looksLikeItineraryRequest(text.toStdString());
    lastUserPrompt_ = text;
    lastRequestAgentMode_ = wantAgent;

    if (aigc::LlmClient::providerRequiresApiKey(cfg.provider) && cfg.apiKey.empty()) {
        // 离线 / 无 Key 模式：命中行程约束请求时优先走本地 C++ 确定性求解引擎
        if (wantAgent && ts::ItineraryAgent::resolveSiteIndex(text.toStdString()) >= 0) {
            const ts::AgentPlanResult plan = ts::ItineraryAgent::planFromPrompt(text.toStdString());
            if (plan.ok) {
                const QString reportMd = QString::fromStdString(
                    ts::ItineraryAgent::formatMarkdownReport(plan));
                sess.history.push_back({"assistant", reportMd.toStdString()});

                ChatBubbleRecord aiRec;
                aiRec.role = QStringLiteral("assistant");
                aiRec.badgeText = QStringLiteral("行程 Agent · 本地 C++ 求解 · %1")
                                      .arg(QString::fromStdString(plan.chosenAlgorithmName));
                aiRec.timeText = nowStr;
                aiRec.content = reportMd;
                aiRec.hasAgentPlan = true;

                AgentMapProjection proj;
                proj.siteIndex = plan.site.index;
                proj.siteName = QString::fromStdString(plan.site.name);
                proj.siteRegion = QString::fromStdString(plan.site.region);
                proj.isCampus = (plan.site.kind == ts::SiteKind::Campus);
                proj.departHour = plan.constraints.departHour;
                proj.metricIndex = (plan.constraints.metric == ts::Metric::Distance) ? 0
                                 : (plan.constraints.metric == ts::Metric::Time) ? 1 : 2;
                proj.startNode = plan.startNode;
                for (int i = 0; i < plan.waypointNodes.size(); ++i) {
                    proj.waypointNodes.push_back(plan.waypointNodes[i]);
                }
                for (int i = 0; i < plan.primary.fullPath.size(); ++i) {
                    proj.fullPath.push_back(plan.primary.fullPath[i]);
                }
                for (int i = 0; i < plan.primary.fullModes.size(); ++i) {
                    proj.fullModes.push_back(plan.primary.fullModes[i]);
                }
                proj.totalDistance = plan.primary.totalDistance;
                proj.totalTravelSeconds = plan.primary.totalTravelSeconds;
                proj.summaryTitle = QStringLiteral("AI 行程 Agent · %1").arg(proj.siteName);
                proj.summaryMeta = QStringLiteral("%1 · %2 站 · 得分 %3 · %4 μs")
                                       .arg(QString::fromStdString(plan.chosenAlgorithmName))
                                       .arg(plan.waypointNodes.size())
                                       .arg(plan.primary.totalReward, 0, 'f', 1)
                                       .arg(plan.primary.micros, 0, 'f', 1);
                QStringList seq;
                for (int i = 0; i < plan.stopNames.size(); ++i) {
                    seq.append(QString::fromStdString(plan.stopNames[i]));
                }
                proj.stopSequenceText = QStringLiteral("行程顺序：%1").arg(seq.join(QStringLiteral(" -> ")));
                proj.constraints = plan.constraints;
                aiRec.agentPlan = proj;

                sess.bubbles.push_back(aiRec);
                appendBubbleWidget(aiRec);
                return;
            }
        }

        const QString localReply = buildLocalGroundedReply(text);
        sess.history.push_back({"assistant", localReply.toStdString()});
        ChatBubbleRecord aiRec;
        aiRec.role = QStringLiteral("assistant");
        aiRec.badgeText = QStringLiteral("本地真实景点攻略库 · %1")
                              .arg(QString::fromUtf8(kPersonas[activePersona_].name));
        aiRec.timeText = nowStr;
        aiRec.content = localReply;
        sess.bubbles.push_back(aiRec);
        appendBubbleWidget(aiRec);
        return;
    }

    // ---- 发起请求 ----
    // 从这里开始一行业务都不再阻塞：请求交给 LlmStreamSession（它用
    // QNetworkReply 的 readyRead 推增量），主线程始终空闲，窗口可以拖动、
    // 可以滚动、可以点「停止」。
    beginStreamingBubble();
    setBusyState(true);
    streamingText_.clear();
    streamingThinking_.clear();
    streamThinkingAutoCollapsed_ = false;
    streamThinkingUserToggled_ = false;
    lastFlush_.invalidate();
    flushScheduled_ = false;

    if (stream_ == nullptr) {
        stream_ = new aigc::LlmStreamSession(this);
        connect(stream_, &aigc::LlmStreamSession::thinkingDelta, this,
                &AiChatWidget::onStreamThinkingDelta);
        connect(stream_, &aigc::LlmStreamSession::delta, this, &AiChatWidget::onStreamDelta);
        connect(stream_, &aigc::LlmStreamSession::completed, this,
                &AiChatWidget::onStreamCompleted);
        connect(stream_, &aigc::LlmStreamSession::failed, this, &AiChatWidget::onStreamFailed);
        connect(stream_, &aigc::LlmStreamSession::retrying, this,
                &AiChatWidget::onStreamRetrying);
    }

    const QString sysPrompt = buildSystemPromptWithContext(text);
    if (!stream_->start(cfg, sysPrompt, sess.history)) {
        // 配置本身就走不通（缺 API Key、模型名为空）：不必等网络
        discardStreamingBubble();
        setBusyState(false);
        sess.history.pop_back();
        aigc::ChatReply bad;
        bad.errorMessage = stream_->startupError();
        bad.usedModel = QString::fromStdString(cfg.modelName);
        ChatBubbleRecord errRec = makeErrorRecord(bad, cfg);
        sess.bubbles.push_back(errRec);
        appendBubbleWidget(errRec);
    }
}

void AiChatWidget::beginStreamingBubble() {
    ChatBubbleRecord rec;
    rec.role = QStringLiteral("assistant");
    rec.badgeText = QStringLiteral("正在连接模型…");
    rec.timeText = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    rec.content = QString();
    rec.isStreaming = true;
    streamBubble_ = appendBubbleWidget(rec, -1);
}

void AiChatWidget::updateStreamThinkingHeader(bool stillThinking) {
    if (streamBubble_.thinkingToggle == nullptr) return;
    const int ms = (stream_ != nullptr) ? stream_->thinkingElapsedMs() : 0;
    const bool expanded =
        (streamBubble_.thinkingBody != nullptr) && streamBubble_.thinkingBody->isVisible();
    streamBubble_.thinkingToggle->setText(
        formatThinkingHeaderText(stillThinking, ms, streamingThinking_.size(), expanded));
}

void AiChatWidget::flushStreamBody() {
    if (!streamingThinking_.isEmpty() && streamBubble_.thinkingBox != nullptr) {
        if (!streamBubble_.thinkingBox->isVisible()) {
            streamBubble_.thinkingBox->setVisible(true);
        }
        if (streamBubble_.thinkingBody != nullptr) {
            streamBubble_.thinkingBody->setTextFormat(Qt::PlainText);
            streamBubble_.thinkingBody->setText(streamingThinking_);
        }
        updateStreamThinkingHeader(streamingText_.isEmpty());
    }
    if (!streamingText_.isEmpty() && streamBubble_.body != nullptr) {
        if (!streamBubble_.body->isVisible()) {
            streamBubble_.body->setVisible(true);
        }
        // 增量阶段按「纯文本 + 自动换行」渲染，比每 60ms 跑一次完整 Markdown
        // 便宜得多；等流结束再一次性换成正式富文本。
        streamBubble_.body->setTextFormat(Qt::PlainText);
        streamBubble_.body->setText(streamingText_);
    }
    lastFlush_.start();
}

void AiChatWidget::discardStreamingBubble() {
    QWidget* row = streamBubble_.row;
    streamBubble_ = BubbleHandles{};
    if (row == nullptr) return;
    if (chatStreamLayout_ != nullptr) chatStreamLayout_->removeWidget(row);
    row->deleteLater();
}

void AiChatWidget::setBusyState(bool busy) {
    streaming_ = busy;
    if (sendBtn_ == nullptr) return;
    // 忙碌时保持可点——那个位置就是「停止」
    sendBtn_->setEnabled(true);
    if (busy) {
        sendBtn_->setText(QStringLiteral("停止  ■"));
        // 走 theme 管理器登记，切主题时这段红色也能被正确换算
        ThemeManager::instance().setSheet(
            sendBtn_,
            QStringLiteral("QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                           " stop:0 #ef4444, stop:1 #dc2626);"
                           "color:#ffffff; border:none; border-radius:12px; font-size:13.5px;"
                           "font-weight:700; padding:0 16px; }"
                           "QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                           " stop:0 #f87171, stop:1 #ef4444); }"));
    } else {
        sendBtn_->setText(QStringLiteral("发送  ↑"));
        ThemeManager::instance().setSheet(
            sendBtn_,
            QStringLiteral("QPushButton { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                           " stop:0 #2563eb, stop:1 #0284c7);"
                           "color:#ffffff; border:none; border-radius:12px; font-size:13.5px;"
                           "font-weight:700; padding:0 16px; }"
                           "QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
                           " stop:0 #3b82f6, stop:1 #0ea5e9); }"));
    }
}

void AiChatWidget::onStreamThinkingDelta(const QString& text) {
    streamingThinking_ += text;
    if (streamBubble_.badge != nullptr && streamingText_.isEmpty()) {
        streamBubble_.badge->setText(QStringLiteral("正在深度思考…"));
    }

    if (!lastFlush_.isValid() || lastFlush_.elapsed() >= 60) {
        flushStreamBody();
        scrollToBottom();
    } else if (!flushScheduled_) {
        flushScheduled_ = true;
        QTimer::singleShot(60, this, [this]() {
            flushScheduled_ = false;
            flushStreamBody();
            scrollToBottom();
        });
    }
}

void AiChatWidget::onStreamDelta(const QString& text) {
    const bool firstContentToken = streamingText_.isEmpty();
    streamingText_ += text;

    if (firstContentToken) {
        if (streamBubble_.badge != nullptr) {
            streamBubble_.badge->setText(QStringLiteral("正在生成回答…"));
        }
        // 市面主流 Agent 交互习惯：思考阶段默认展开，正文一旦开始输出自动收起思考框（若用户未手动操作）
        if (!streamingThinking_.isEmpty() && !streamThinkingAutoCollapsed_ &&
            !streamThinkingUserToggled_ && streamBubble_.thinkingBody != nullptr) {
            streamThinkingAutoCollapsed_ = true;
            streamBubble_.thinkingBody->setVisible(false);
            updateStreamThinkingHeader(false);
        }
    }

    // 节流：token 可能每几毫秒来一个，逐字重排富文本会白烧 CPU。
    // 60ms 一刷这个节奏人眼看起来就是连续出字。
    if (!lastFlush_.isValid() || lastFlush_.elapsed() >= 60) {
        flushStreamBody();
        scrollToBottom();
    } else if (!flushScheduled_) {
        flushScheduled_ = true;
        QTimer::singleShot(60, this, [this]() {
            flushScheduled_ = false;
            flushStreamBody();
            scrollToBottom();
        });
    }
}

void AiChatWidget::onStreamRetrying(int attempt, int maxAttempts, const QString& reason) {
    if (streamBubble_.badge != nullptr) {
        streamBubble_.badge->setText(
            QStringLiteral("连接不稳定，重试 %1/%2 · %3").arg(attempt).arg(maxAttempts).arg(reason));
    }
}

void AiChatWidget::onStreamCompleted(const travel::aigc::ChatReply& reply) {
    setBusyState(false);

    const int idx = activeSessionIdx_;
    if (idx < 0 || idx >= static_cast<int>(sessions_.size())) return;
    auto& sess = sessions_[static_cast<size_t>(idx)];

    // 骨架气泡只是过渡：正式记录要从完整文本重新渲染一次。
    // 复制按钮要把整段文本绑进去、景点定位胶囊要扫描全文匹配地名，
    // 这些在增量阶段都拿不到，所以这里重建而不是原地改。
    discardStreamingBubble();

    if (!reply.ok) {
        sess.history.pop_back();  // 去掉本轮用户消息，重试时不会累积
        ChatBubbleRecord errRec = makeErrorRecord(reply, currentConfig());
        sess.bubbles.push_back(errRec);
        appendBubbleWidget(errRec);
        return;
    }

    // 兜底分离内嵌在正文中的 <think> / <thought> 标签，确保思考过程和正式回答彻底分开
    QString finalThinking = reply.thinkingText.trimmed();
    QString finalContent = reply.replyText.trimmed();
    if (!finalContent.isEmpty()) {
        QString inlineThink;
        QString stripped;
        aigc::LlmClient::splitInlineThinking(finalContent, &inlineThink, &stripped);
        if (!inlineThink.isEmpty()) {
            if (!finalThinking.isEmpty()) finalThinking += QStringLiteral("\n\n");
            finalThinking += inlineThink;
            finalContent = stripped;
        }
    }

    QString displayContent = finalContent;
    ChatBubbleRecord aiRec;
    aiRec.role = QStringLiteral("assistant");
    aiRec.thinkingContent = finalThinking;
    aiRec.thinkingMs = reply.thinkingMs;
    // 历史气泡默认收起思考过程；若极端情况仅有思考无正文，则默认展开避免白板
    aiRec.thinkingExpanded = displayContent.isEmpty() && !finalThinking.isEmpty();
    QString badge = QStringLiteral("%1 · %2 · %3 ms")
                        .arg(aigc::LlmClient::providerDisplayName(currentConfig().provider),
                             reply.usedModel)
                        .arg(reply.elapsedMs);
    if (reply.cacheHit) {
        badge = QStringLiteral("本地缓存（零计费）· ") + reply.usedModel;
    } else if (reply.retryCount > 0) {
        badge += QStringLiteral(" · 重试 %1 次").arg(reply.retryCount);
    }

    // 神经符号融合：只在纯净正文 finalContent 上提取 agent_plan，不被思考草稿干扰
    ts::ItineraryConstraints agentC;
    std::string cleanedFromLlm;
    bool gotConstraints = ts::ItineraryAgent::parseConstraintsFromJson(
        finalContent.toStdString(), &agentC, &cleanedFromLlm);
    if (!gotConstraints && lastRequestAgentMode_ &&
        ts::ItineraryAgent::resolveSiteIndex(lastUserPrompt_.toStdString()) >= 0) {
        agentC = ts::ItineraryAgent::parseConstraintsFromPrompt(lastUserPrompt_.toStdString());
        cleanedFromLlm = finalContent.toStdString();
        gotConstraints = true;
    }
    if (gotConstraints && (agentC.siteIndex >= 0 || !agentC.siteKeyword.empty())) {
        const ts::AgentPlanResult plan = ts::ItineraryAgent::solve(agentC);
        if (plan.ok) {
            const QString llmPart = QString::fromStdString(cleanedFromLlm).trimmed();
            const QString reportMd = QString::fromStdString(
                ts::ItineraryAgent::formatMarkdownReport(plan));
            displayContent = llmPart.isEmpty()
                                 ? reportMd
                                 : (llmPart + QStringLiteral("\n\n") + reportMd);
            badge += QStringLiteral(" · 已通过本地路网核验");

            aiRec.hasAgentPlan = true;
            AgentMapProjection proj;
            proj.siteIndex = plan.site.index;
            proj.siteName = QString::fromStdString(plan.site.name);
            proj.siteRegion = QString::fromStdString(plan.site.region);
            proj.isCampus = (plan.site.kind == ts::SiteKind::Campus);
            proj.departHour = plan.constraints.departHour;
            proj.metricIndex = (plan.constraints.metric == ts::Metric::Distance) ? 0
                             : (plan.constraints.metric == ts::Metric::Time) ? 1 : 2;
            proj.startNode = plan.startNode;
            for (int i = 0; i < plan.waypointNodes.size(); ++i) {
                proj.waypointNodes.push_back(plan.waypointNodes[i]);
            }
            for (int i = 0; i < plan.primary.fullPath.size(); ++i) {
                proj.fullPath.push_back(plan.primary.fullPath[i]);
            }
            for (int i = 0; i < plan.primary.fullModes.size(); ++i) {
                proj.fullModes.push_back(plan.primary.fullModes[i]);
            }
            proj.totalDistance = plan.primary.totalDistance;
            proj.totalTravelSeconds = plan.primary.totalTravelSeconds;
            proj.summaryTitle = QStringLiteral("AI 行程 Agent · %1").arg(proj.siteName);
            proj.summaryMeta = QStringLiteral("%1 · %2 站 · 得分 %3 · %4 μs")
                                   .arg(QString::fromStdString(plan.chosenAlgorithmName))
                                   .arg(plan.waypointNodes.size())
                                   .arg(plan.primary.totalReward, 0, 'f', 1)
                                   .arg(plan.primary.micros, 0, 'f', 1);
            QStringList seq;
            for (int i = 0; i < plan.stopNames.size(); ++i) {
                seq.append(QString::fromStdString(plan.stopNames[i]));
            }
            proj.stopSequenceText = QStringLiteral("行程顺序：%1").arg(seq.join(QStringLiteral(" -> ")));
            proj.constraints = plan.constraints;
            aiRec.agentPlan = proj;
        }
    }

    if (displayContent.isEmpty() && !finalThinking.isEmpty()) {
        displayContent = QStringLiteral("_（模型仅输出了思考过程，可展开上方思考面板查看）_");
    }
    // 写入多轮上下文时只存纯净正文，绝不把思考草稿混入下一轮 prompt
    if (!finalContent.isEmpty()) {
        sess.history.push_back({"assistant", displayContent.toStdString()});
    }
    aiRec.badgeText = badge;
    aiRec.timeText = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    aiRec.content = displayContent;
    sess.bubbles.push_back(aiRec);
    appendBubbleWidget(aiRec, static_cast<int>(sess.bubbles.size()) - 1);
}

void AiChatWidget::onStreamFailed(const QString& message, int httpStatus, int elapsedMs) {
    setBusyState(false);
    discardStreamingBubble();

    const int idx = activeSessionIdx_;
    if (idx < 0 || idx >= static_cast<int>(sessions_.size())) return;
    auto& sess = sessions_[static_cast<size_t>(idx)];
    sess.history.pop_back();

    aigc::ChatReply bad;
    bad.ok = false;
    bad.errorMessage = message;
    bad.httpStatus = httpStatus;
    bad.elapsedMs = elapsedMs;
    const auto cfg = currentConfig();
    bad.usedModel = cfg.modelName.empty() ? aigc::LlmClient::defaultModel(cfg.provider)
                                          : QString::fromStdString(cfg.modelName);

    ChatBubbleRecord errRec = makeErrorRecord(bad, cfg);
    sess.bubbles.push_back(errRec);
    appendBubbleWidget(errRec);
}

AiChatWidget::ChatBubbleRecord AiChatWidget::makeErrorRecord(
    const travel::aigc::ChatReply& reply, const aigc::ChatEndpointConfig& cfg) const {
    const bool isQuotaZero = reply.errorMessage.contains(QStringLiteral("limit: 0")) ||
                             reply.errorMessage.contains(QStringLiteral("RESOURCE_EXHAUSTED")) ||
                             reply.errorMessage.contains(QStringLiteral("HTTP 429"));
    ChatBubbleRecord errRec;
    errRec.role = QStringLiteral("error");
    errRec.badgeText = QStringLiteral("接口调用诊断 · %1").arg(reply.usedModel);
    errRec.timeText = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    errRec.isQuotaZero = isQuotaZero;
    const bool isAuth401 = (reply.httpStatus == 401) ||
                           reply.errorMessage.contains(QStringLiteral("HTTP 401"));
    errRec.content = isQuotaZero
        ? QStringLiteral("**已成功连通服务器**，但模型 `%1` 在当前账号 Free Tier 免费额度为 0（仅付费可用）或已达频控上限。\n\n"
                         "原始返回：%2\n\n"
                         "**建议：** 点击下方绿色按钮一键切换至免费额度友好的 `gemini-3.5-flash-lite` 后重试。")
              .arg(reply.usedModel, reply.errorMessage)
        : (cfg.provider == ChatProvider::WorkBuddyLocal
               ? QStringLiteral("%1\n\n**本机 WorkBuddy 接入层排查清单：**\n"
                                "- ① 程序已内嵌反代脚本并支持**自动无黑框启动**（优先使用 Node.js 18+，未安装 Node.js 时自动复用 WorkBuddy 自带运行时），若仍启动失败请确认端口 `18765` 未被占用；\n"
                                "- ② 确认本机已安装并登录 WorkBuddy 桌面客户端且凭证未过期；\n"
                                "- ③ 点击顶部「测试 / 拉取模型」一键刷新可用模型列表。")
                     .arg(reply.errorMessage)
               : (isAuth401 && cfg.provider == ChatProvider::ZhipuGlm
                      ? QStringLiteral("%1\n\n**智谱 HTTP 401 排查清单：**\n"
                                       "- ① 请确认使用 **智谱开放平台标准「通用 API Key」**（若购买的是「编程套餐 Coding Plan」专属 Key，需在接口地址填 `https://open.bigmodel.cn/api/coding/paas/v4`）；\n"
                                       "- ② 请确认账号已完成实名认证且该 Key 未在控制台删除/停用；\n"
                                       "- ③ 粘贴 Key 时无需手动加 `Bearer `，程序已自动清洗空格与签发鉴权。")
                            .arg(reply.errorMessage)
                      : QStringLiteral("%1\n\n建议点右上角 **「⚙ 接口与密钥」** 检查 API Key、模型名或代理 Base URL。")
                            .arg(reply.errorMessage)));
    return errRec;
}

void AiChatWidget::runDemo() {
    promptInput_->setText(QStringLiteral("帮我规划北京故宫+天坛+颐和园2日精华游"));
    onSendMessage();
}

}  // namespace travel::ui
