// src/ui/ai_chat_widget.cpp
#include "ai_chat_widget.h"

#include <QCoreApplication>
#include <QFrame>
#include <QGroupBox>
#include <QRegularExpression>
#include <QScrollBar>
#include <QVBoxLayout>

#include "app_theme.h"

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

QString markdownToSafeHtml(const QString& raw) {
    QString esc = raw.toHtmlEscaped();
    // 标题 ### / ##
    esc.replace(QRegularExpression(QStringLiteral("(?m)^###\\s+(.+)$")),
                QStringLiteral("<div style='font-size:14px; font-weight:800; color:#1e3a8a; margin:8px 0 4px 0;'>\\1</div>"));
    esc.replace(QRegularExpression(QStringLiteral("(?m)^##\\s+(.+)$")),
                QStringLiteral("<div style='font-size:15px; font-weight:800; color:#0f172a; margin:10px 0 4px 0;'>\\1</div>"));
    // 粗体 **...**
    esc.replace(QRegularExpression(QStringLiteral("\\*\\*([^*]+)\\*\\*")),
                QStringLiteral("<b style='color:#0f172a;'>\\1</b>"));
    // 行内代码 `...`
    esc.replace(QRegularExpression(QStringLiteral("`([^`]+)`")),
                QStringLiteral("<span style='background:#f1f5f9; color:#1d4ed8; padding:1px 5px; border-radius:4px; font-family:Consolas,monospace;'>\\1</span>"));
    // 列表项
    esc.replace(QRegularExpression(QStringLiteral("(?m)^[-*]\\s+")), QStringLiteral("• "));
    esc.replace(QStringLiteral("\n"), QStringLiteral("<br>"));
    return esc;
}

}  // namespace

AiChatWidget::AiChatWidget(QWidget* parent) : QWidget(parent) {
    setupUi();
    loadInitialConfig();
    renderWelcomeCard();
}

void AiChatWidget::setupUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(12);

    // 顶部标题栏
    auto* topBar = new QHBoxLayout();
    auto* titleLbl = new QLabel(QStringLiteral("AI 智游对话助手 · 全主流大模型行程规划（Gemini / Claude / GPT / DeepSeek / 国产全系 / Ollama）"), this);
    titleLbl->setStyleSheet(QStringLiteral("font-size:17px; font-weight:800; color:#0f172a;"));
    topBar->addWidget(titleLbl);
    topBar->addStretch(1);

    topModeBadge_ = new QLabel(QStringLiteral("已兼容 17 家主流大模型"), this);
    topModeBadge_->setStyleSheet(QStringLiteral(
        "background:#dbeafe; color:#1d4ed8; padding:5px 13px; border-radius:12px;"
        "font-size:12px; font-weight:700;"));
    topBar->addWidget(topModeBadge_);
    root->addLayout(topBar);

    // 1. 大模型接口配置卡片（完整覆盖 Gemini 原生 / Claude 原生 / OpenAI 兼容 / 国产主流 / 本地 Ollama）
    auto* cfgCard = new QGroupBox(QStringLiteral("大模型 API 配置（支持 Google Gemini、Anthropic Claude、OpenAI、DeepSeek、通义千问、豆包、Kimi、智谱、混元、文心、MiniMax、Grok、OpenRouter、本地 Ollama）"), this);
    applyCardShadow(cfgCard, 14, 3, 14);
    auto* cfgVBox = new QVBoxLayout(cfgCard);
    cfgVBox->setSpacing(8);

    auto* row1 = new QHBoxLayout();
    row1->setSpacing(10);
    row1->addWidget(new QLabel(QStringLiteral("大模型引擎:")));
    providerCombo_ = new QComboBox();
    for (ChatProvider prov : aigc::LlmClient::allChatProviders()) {
        providerCombo_->addItem(aigc::LlmClient::providerDisplayName(prov), static_cast<int>(prov));
    }
    providerCombo_->setMinimumWidth(230);
    row1->addWidget(providerCombo_);

    row1->addWidget(new QLabel(QStringLiteral("对话模型:")));
    modelCombo_ = new QComboBox();
    modelCombo_->setEditable(true);
    modelCombo_->setMinimumWidth(215);
    row1->addWidget(modelCombo_, 1);

    testConnBtn_ = new QPushButton(QStringLiteral("测试连接 / 拉取模型"));
    testConnBtn_->setProperty("role", QStringLiteral("accent"));
    testConnBtn_->setCursor(Qt::PointingHandCursor);
    row1->addWidget(testConnBtn_);

    saveCfgBtn_ = new QPushButton(QStringLiteral("保存配置到本地"));
    saveCfgBtn_->setProperty("role", QStringLiteral("secondary"));
    saveCfgBtn_->setCursor(Qt::PointingHandCursor);
    row1->addWidget(saveCfgBtn_);
    cfgVBox->addLayout(row1);

    auto* row2 = new QHBoxLayout();
    row2->setSpacing(10);
    row2->addWidget(new QLabel(QStringLiteral("接口地址:")));
    baseUrlInput_ = new QLineEdit();
    baseUrlInput_->setPlaceholderText(QStringLiteral("https://generativelanguage.googleapis.com（可填任意反向代理或中转 Base URL）"));
    row2->addWidget(baseUrlInput_, 2);

    row2->addWidget(new QLabel(QStringLiteral("API Key:")));
    apiKeyInput_ = new QLineEdit();
    apiKeyInput_->setEchoMode(QLineEdit::Password);
    apiKeyInput_->setPlaceholderText(QStringLiteral("填入 Gemini API Key（AIza...）或各平台 Key，支持环境变量 GEMINI_API_KEY"));
    row2->addWidget(apiKeyInput_, 2);

    showKeyCheck_ = new QCheckBox(QStringLiteral("显示"));
    connect(showKeyCheck_, &QCheckBox::toggled, this, [this](bool on) {
        apiKeyInput_->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    row2->addWidget(showKeyCheck_);
    cfgVBox->addLayout(row2);

    connStatusLabel_ = new QLabel(
        QStringLiteral("提示：填入 Google Gemini API Key 后点击「测试连接 / 拉取模型」可自动拉取您账户下最新可用模型；未填 Key 时也可先体验本地 459 景点知识库问答。"));
    connStatusLabel_->setWordWrap(true);
    connStatusLabel_->setStyleSheet(QStringLiteral("color:#475569; font-size:12px;"));
    cfgVBox->addWidget(connStatusLabel_);

    root->addWidget(cfgCard);

    // 2. 主对话流展示框
    chatView_ = new QTextBrowser(this);
    chatView_->setOpenExternalLinks(true);
    chatView_->setStyleSheet(QStringLiteral(
        "QTextBrowser { background:#ffffff; border:1px solid #e2e8f0; border-radius:14px; padding:12px; }"));
    applyCardShadow(chatView_, 14, 3, 14);
    root->addWidget(chatView_, 1);

    // 动态识别景点直达地图胶囊栏（默认隐藏，识别到景点时弹出）
    spotChipsWrap_ = new QWidget(this);
    spotChipsRow_ = new QHBoxLayout(spotChipsWrap_);
    spotChipsRow_->setContentsMargins(0, 0, 0, 0);
    spotChipsRow_->setSpacing(8);
    spotChipsWrap_->setVisible(false);
    root->addWidget(spotChipsWrap_);

    // 3. 快捷旅行提问胶囊
    auto* quickRow = new QHBoxLayout();
    quickRow->setSpacing(8);
    auto* qLbl = new QLabel(QStringLiteral("快捷提问:"));
    qLbl->setStyleSheet(QStringLiteral("color:#64748b; font-size:12px; font-weight:700;"));
    quickRow->addWidget(qLbl);

    const QStringList quickPrompts = {
        QStringLiteral("帮我规划北京故宫+天坛+颐和园2日精华游"),
        QStringLiteral("去杭州西湖怎么避开人流？有哪些真实避坑建议？"),
        QStringLiteral("对比推荐黄山、九寨沟和张家界的最佳游览路线"),
        QStringLiteral("规划北京邮电大学+清华+北大高校文化一日游")
    };
    for (const QString& qp : quickPrompts) {
        auto* btn = new QPushButton(qp);
        btn->setProperty("role", QStringLiteral("secondary"));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background:#ffffff; color:#334155; border:1px solid #cbd5e1; border-radius:14px;"
            "padding:5px 12px; font-size:12px; font-weight:600; }"
            "QPushButton:hover { background:#eff6ff; color:#1d4ed8; border-color:#93c5fd; }"));
        connect(btn, &QPushButton::clicked, this, [this, qp]() {
            promptInput_->setText(qp);
            onSendMessage();
        });
        quickRow->addWidget(btn);
    }
    quickRow->addStretch(1);
    root->addLayout(quickRow);

    // 4. 底部消息输入框
    auto* inputRow = new QHBoxLayout();
    inputRow->setSpacing(10);
    promptInput_ = new QLineEdit(this);
    promptInput_->setMinimumHeight(40);
    promptInput_->setPlaceholderText(QStringLiteral("向 Gemini / 大模型提问：行程规划、景点避坑、预算建议、路线安排、历史文化讲解..."));
    inputRow->addWidget(promptInput_, 1);

    sendBtn_ = new QPushButton(QStringLiteral("发送给大模型"), this);
    sendBtn_->setMinimumHeight(40);
    sendBtn_->setMinimumWidth(128);
    sendBtn_->setCursor(Qt::PointingHandCursor);
    inputRow->addWidget(sendBtn_);

    auto* clearBtn = new QPushButton(QStringLiteral("清空对话"), this);
    clearBtn->setProperty("role", QStringLiteral("secondary"));
    clearBtn->setMinimumHeight(40);
    clearBtn->setCursor(Qt::PointingHandCursor);
    inputRow->addWidget(clearBtn);
    root->addLayout(inputRow);

    connect(providerCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AiChatWidget::onProviderChanged);
    connect(testConnBtn_, &QPushButton::clicked, this, &AiChatWidget::onTestConnection);
    connect(saveCfgBtn_, &QPushButton::clicked, this, &AiChatWidget::onSaveConfig);
    connect(sendBtn_, &QPushButton::clicked, this, &AiChatWidget::onSendMessage);
    connect(promptInput_, &QLineEdit::returnPressed, this, &AiChatWidget::onSendMessage);
    connect(clearBtn, &QPushButton::clicked, this, &AiChatWidget::onClearChat);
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
        apiKeyInput_->setText(QString::fromStdString(cfg.apiKey));
        topModeBadge_->setText(QStringLiteral("● 已载入 %1 密钥")
                                   .arg(aigc::LlmClient::providerDisplayName(cfg.provider)));
        topModeBadge_->setStyleSheet(QStringLiteral(
            "background:#d1fae5; color:#047857; padding:5px 13px; border-radius:12px;"
            "font-size:12px; font-weight:700;"));
    }
}

void AiChatWidget::onProviderChanged(int) {
    const auto prov = static_cast<ChatProvider>(providerCombo_->currentData().toInt());
    baseUrlInput_->setText(aigc::LlmClient::defaultBaseUrl(prov));
    modelCombo_->clear();
    modelCombo_->addItems(aigc::LlmClient::presetModels(prov));
    modelCombo_->setCurrentText(aigc::LlmClient::defaultModel(prov));
    if (prov == ChatProvider::OllamaLocal) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("本地 Ollama 无需 API Key，直接点击「测试连接 / 拉取模型」或发消息"));
    } else if (prov == ChatProvider::GoogleGemini) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("填入 Google Gemini API Key（AIza...），支持自定义代理 Base URL"));
    } else if (prov == ChatProvider::AnthropicClaude) {
        apiKeyInput_->setPlaceholderText(QStringLiteral("填入 Anthropic Claude API Key（sk-ant-...），走原生 /v1/messages 协议"));
    } else {
        apiKeyInput_->setPlaceholderText(QStringLiteral("填入 %1 API Key（支持本地保存或环境变量）")
                                             .arg(aigc::LlmClient::providerDisplayName(prov)));
    }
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

void AiChatWidget::onTestConnection() {
    auto cfg = currentConfig();
    testConnBtn_->setEnabled(false);
    connStatusLabel_->setStyleSheet(QStringLiteral("color:#2563eb; font-weight:600; font-size:12px;"));
    connStatusLabel_->setText(QStringLiteral("正在连接 %1 并拉取可用模型列表...").arg(baseUrlInput_->text().trimmed()));
    QCoreApplication::processEvents();

    const auto res = aigc::LlmClient::testConnectionAndListModels(cfg);
    testConnBtn_->setEnabled(true);

    if (res.ok) {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✔ ") + res.message);
        topModeBadge_->setText(QStringLiteral("● %1 在线 (%2 ms)")
                                   .arg(aigc::LlmClient::providerDisplayName(cfg.provider))
                                   .arg(res.elapsedMs));
        topModeBadge_->setStyleSheet(QStringLiteral(
            "background:#d1fae5; color:#047857; padding:5px 13px; border-radius:12px;"
            "font-size:12px; font-weight:700;"));
        if (!res.models.isEmpty()) {
            const QString prev = modelCombo_->currentText().trimmed();
            modelCombo_->clear();
            modelCombo_->addItems(res.models);
            if (!prev.isEmpty() && res.models.contains(prev)) {
                modelCombo_->setCurrentText(prev);
            }
        }
    } else {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✖ 连接失败：%1（若使用 Google 官方地址超时，可填入代理/中转 Base URL 或切换国内模型）")
                                      .arg(res.message));
    }
}

void AiChatWidget::onSaveConfig() {
    auto cfg = currentConfig();
    if (aigc::LlmClient::saveConfigToLocal(cfg)) {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(
            QStringLiteral("✔ 已保存至本地 config/secrets.json（已被 .gitignore 忽略，绝不上传仓库），对话助手与 AIGC 动画均会自动复用。"));
        if (!cfg.apiKey.empty()) {
            topModeBadge_->setText(QStringLiteral("● 已保存 %1 配置")
                                       .arg(aigc::LlmClient::providerDisplayName(cfg.provider)));
            topModeBadge_->setStyleSheet(QStringLiteral(
                "background:#d1fae5; color:#047857; padding:5px 13px; border-radius:12px;"
                "font-size:12px; font-weight:700;"));
        }
    } else {
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✖ 保存 config/secrets.json 失败，请检查目录写权限。"));
    }
}

void AiChatWidget::renderWelcomeCard() {
    transcriptHtml_.clear();
    const QString welcome = QStringLiteral(
        "<table width='100%' cellspacing='0' cellpadding='16' bgcolor='#1e3a8a' style='margin-bottom:14px;'>"
        "<tr><td>"
        "<div style='font-size:12px; color:#93c5fd; font-weight:700; margin-bottom:4px;'>✦ 智能旅游规划顾问 · 深度联动高德实景地图与 459 个真实景点库</div>"
        "<div style='font-size:18px; font-weight:800; color:#ffffff; margin-bottom:8px;'>你好！我是智游 AI 对话助手（已全面兼容市面上 17 家主流大模型）</div>"
        "<div style='font-size:13px; color:#e0f2fe; line-height:1.7;'>"
        "• <b>国际旗舰</b>：Google Gemini 原生 API、Anthropic Claude 原生 API、OpenAI GPT、xAI Grok、OpenRouter。<br>"
        "• <b>国内主流</b>：DeepSeek、阿里云通义千问、字节豆包（火山方舟）、月之暗面 Kimi、智谱 GLM、腾讯混元、百度千帆文心、MiniMax、零一万物、硅基流动。<br>"
        "• <b>离线/中转</b>：本地 Ollama（免 Key 直连）及任意 OneAPI / NewAPI 中转站；回复中提到的景点自动生成<b>「一键定位到高德实景地图」</b>按钮。"
        "</div>"
        "</td></tr></table>");
    transcriptHtml_.append(welcome);
    chatView_->setHtml(transcriptHtml_.join(QString()));
}

void AiChatWidget::appendMessageHtml(const QString& htmlBlock) {
    transcriptHtml_.append(htmlBlock);
    chatView_->setHtml(transcriptHtml_.join(QString()));
    if (auto* sb = chatView_->verticalScrollBar()) {
        sb->setValue(sb->maximum());
    }
}

QString AiChatWidget::buildSystemPromptWithContext(const QString& userPrompt) const {
    QString sys = QStringLiteral(
        "你是「智游 · TravelAI」个性化旅游系统的专业旅行规划顾问。"
        "请用简洁、实用、条理清晰的中文回答，优先给出真实可执行的行程路线、预约/交通避坑建议、游览顺序与时间分配。"
        "以下是系统内已收录且可一键在高德实景地图精准定位的相关景点参考信息：\n");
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
    return sys;
}

QString AiChatWidget::buildLocalGroundedReply(const QString& userPrompt) const {
    QStringList matchedBlocks;
    // 优先精准匹配提问中点名的具体景点；若未点名具体景点再按城市匹配
    for (const auto& sp : knownSpots()) {
        const QString name = QString::fromUtf8(sp.name);
        if (userPrompt.contains(name)) {
            matchedBlocks.append(QStringLiteral("**%1（%2）**\n- %3")
                                     .arg(name, QString::fromUtf8(sp.city), QString::fromUtf8(sp.tips)));
        }
    }
    if (matchedBlocks.isEmpty()) {
        for (const auto& sp : knownSpots()) {
            const QString city = QString::fromUtf8(sp.city);
            if (userPrompt.contains(city)) {
                matchedBlocks.append(QStringLiteral("**%1（%2）**\n- %3")
                                         .arg(QString::fromUtf8(sp.name), city, QString::fromUtf8(sp.tips)));
            }
        }
    }
    if (!matchedBlocks.isEmpty()) {
        return QStringLiteral(
                   "### 基于系统真实景点与攻略库的行程建议\n\n%1\n\n"
                   "### 操作提示\n"
                   "- 点击下方识别出的景点胶囊，可直接跳转到「实景地图与导航」进行高德 GCJ-02 精准定位与路线规划。\n"
                   "- 在上方填入 **Google Gemini API Key**（或 DeepSeek / 通义千问 Key）即可开启真正的云端大语言模型多轮自由对话与定制攻略生成。")
            .arg(matchedBlocks.join(QStringLiteral("\n\n")));
    }
    return QStringLiteral(
        "### 当前处于本地知识库预览模式（尚未填入 API Key）\n\n"
        "您可以先尝试提问包含 **故宫、天坛、颐和园、西湖、黄山、九寨沟、兵马俑、乌镇、张家界、北邮、清华、北大** 的行程规划问题，系统会结合内置真实攻略给出建议并支持一键跳转高德实景地图。\n\n"
        "**开启 Google Gemini 真实大模型对话只需两步：**\n"
        "- 在上方「API Key」栏粘贴您的 Gemini API Key（如境内使用可同时填写中转 Base URL），点击「测试连接 / 拉取模型」即可直连真实大模型！\n"
        "- 也支持切换至 **DeepSeek / 阿里云通义千问 / 智谱 GLM / 硅基流动** 等国内直连大模型。");
}

void AiChatWidget::refreshDetectedSpotChips(const QString& text) {
    while (QLayoutItem* item = spotChipsRow_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }

    int count = 0;
    auto* prefix = new QLabel(QStringLiteral("直达高德实景地图:"));
    prefix->setStyleSheet(QStringLiteral("color:#0f172a; font-size:12px; font-weight:700;"));
    spotChipsRow_->addWidget(prefix);

    for (const auto& sp : knownSpots()) {
        const QString name = QString::fromUtf8(sp.name);
        if (text.contains(name)) {
            const QString city = QString::fromUtf8(sp.city);
            const double lat = sp.wgsLat;
            const double lon = sp.wgsLon;
            const bool isCampus = sp.isCampus;
            auto* chip = new QPushButton(QStringLiteral("★ 定位 %1（%2）→").arg(name, city));
            chip->setProperty("role", QStringLiteral("accent"));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setStyleSheet(QStringLiteral(
                "QPushButton { background:#ecfdf5; color:#047857; border:1px solid #6ee7b7; border-radius:14px;"
                "padding:5px 13px; font-size:12px; font-weight:700; }"
                "QPushButton:hover { background:#10b981; color:#ffffff; border-color:#059669; }"));
            connect(chip, &QPushButton::clicked, this, [this, name, city, lat, lon, isCampus]() {
                emit navigateToSpotRequested(name, city, lat, lon, isCampus);
            });
            spotChipsRow_->addWidget(chip);
            if (++count >= 5) break;
        }
    }
    spotChipsRow_->addStretch(1);
    spotChipsWrap_->setVisible(count > 0);
}

void AiChatWidget::onSendMessage() {
    const QString text = promptInput_->text().trimmed();
    if (text.isEmpty()) return;
    promptInput_->clear();

    // 渲染用户消息气泡
    appendMessageHtml(QStringLiteral(
                          "<table width='100%' cellspacing='0' cellpadding='0' style='margin:8px 0;'><tr>"
                          "<td width='22%'></td>"
                          "<td align='right'>"
                          "<div style='display:inline-block; background:#2563eb; color:#ffffff; padding:10px 15px;"
                          "border-radius:14px; font-size:13.5px; line-height:1.55; text-align:left;'>%1</div>"
                          "</td></tr></table>")
                          .arg(text.toHtmlEscaped().replace(QStringLiteral("\n"), QStringLiteral("<br>"))));

    history_.push_back({"user", text.toStdString()});
    if (history_.size() > 16) {
        history_.erase(history_.begin(), history_.begin() + 2);
    }

    auto cfg = currentConfig();
    if (aigc::LlmClient::providerRequiresApiKey(cfg.provider) && cfg.apiKey.empty()) {
        const QString localReply = buildLocalGroundedReply(text);
        history_.push_back({"assistant", localReply.toStdString()});
        appendMessageHtml(QStringLiteral(
                              "<div style='background:#f8fafc; border:1px solid #e2e8f0; border-left:4px solid #64748b;"
                              "border-radius:12px; padding:12px 16px; margin:8px 0;'>"
                              "<div style='font-size:11.5px; font-weight:700; color:#475569; margin-bottom:6px;'>"
                              "✦ 本地旅游知识库回复（尚未配置 API Key，填入 Gemini / DeepSeek Key 即可直连真实大模型）</div>"
                              "<div style='font-size:13.5px; color:#1e293b; line-height:1.68;'>%1</div></div>")
                              .arg(markdownToSafeHtml(localReply)));
        refreshDetectedSpotChips(text + QStringLiteral(" ") + localReply);
        return;
    }

    sendBtn_->setEnabled(false);
    sendBtn_->setText(QStringLiteral("大模型思考中..."));
    connStatusLabel_->setStyleSheet(QStringLiteral("color:#2563eb; font-weight:600; font-size:12px;"));
    connStatusLabel_->setText(QStringLiteral("正在调用 %1（%2）生成回复...")
                                  .arg(aigc::LlmClient::providerDisplayName(cfg.provider),
                                       QString::fromStdString(cfg.modelName)));
    QCoreApplication::processEvents();

    const QString sysPrompt = buildSystemPromptWithContext(text);
    const auto reply = aigc::LlmClient::chat(cfg, sysPrompt, history_);

    sendBtn_->setEnabled(true);
    sendBtn_->setText(QStringLiteral("发送给大模型"));

    if (reply.ok) {
        history_.push_back({"assistant", reply.replyText.toStdString()});
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#059669; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✔ %1 回复成功（耗时 %2 ms）")
                                      .arg(reply.usedModel)
                                      .arg(reply.elapsedMs));
        appendMessageHtml(QStringLiteral(
                              "<div style='background:#ffffff; border:1px solid #dbeafe; border-left:4px solid #2563eb;"
                              "border-radius:12px; padding:13px 16px; margin:8px 0;'>"
                              "<div style='font-size:11.5px; font-weight:700; color:#1d4ed8; margin-bottom:6px;'>"
                              "✦ %1 · %2（%3 ms）</div>"
                              "<div style='font-size:13.5px; color:#0f172a; line-height:1.7;'>%4</div></div>")
                              .arg(aigc::LlmClient::providerDisplayName(cfg.provider),
                                   reply.usedModel,
                                   QString::number(reply.elapsedMs),
                                   markdownToSafeHtml(reply.replyText)));
        refreshDetectedSpotChips(text + QStringLiteral(" ") + reply.replyText);
    } else {
        history_.pop_back();
        connStatusLabel_->setStyleSheet(QStringLiteral("color:#dc2626; font-weight:700; font-size:12px;"));
        connStatusLabel_->setText(QStringLiteral("✖ 调用失败：%1").arg(reply.errorMessage));
        const bool isQuotaZero = reply.errorMessage.contains(QStringLiteral("limit: 0")) ||
                                 reply.errorMessage.contains(QStringLiteral("RESOURCE_EXHAUSTED")) ||
                                 reply.errorMessage.contains(QStringLiteral("HTTP 429"));
        const QString hintHtml = isQuotaZero
            ? QStringLiteral("<b>原因说明：</b>接口与 Key 均已成功连通，但当前模型（<code>%1</code>）在您账号的 Free Tier 免费额度为 <b>0</b>（仅付费账号可用）或已达频控上限。<br>"
                             "<b>解决方法：</b>请在上方「对话模型」改选 <b><code>gemini-3.5-flash-lite</code></b>（或其他带 <code>flash-lite</code> 的免费额度模型），或在 Google AI Studio 绑定计费账号。")
                  .arg(reply.usedModel.toHtmlEscaped())
            : QStringLiteral("建议检查：① API Key 是否有效；② 模型名是否可用（可点「测试连接 / 拉取模型」自动获取）；③ 若直连 Google 域名超时，可在「接口地址」填入代理/中转 Base URL。");
        appendMessageHtml(QStringLiteral(
                              "<div style='background:#fef2f2; border:1px solid #fecaca; border-left:4px solid #dc2626;"
                              "border-radius:12px; padding:12px 16px; margin:8px 0;'>"
                              "<div style='font-size:12px; font-weight:700; color:#b91c1c; margin-bottom:4px;'>"
                              "✖ 大模型接口调用失败（%1）</div>"
                              "<div style='font-size:12.5px; color:#7f1d1d; line-height:1.6;'>%2<br><br>%3</div></div>")
                              .arg(reply.usedModel, reply.errorMessage.toHtmlEscaped(), hintHtml));
    }
}

void AiChatWidget::onClearChat() {
    history_.clear();
    spotChipsWrap_->setVisible(false);
    renderWelcomeCard();
}

void AiChatWidget::runDemo() {
    promptInput_->setText(QStringLiteral("帮我规划北京故宫+天坛+颐和园2日精华游"));
    onSendMessage();
}

}  // namespace travel::ui
