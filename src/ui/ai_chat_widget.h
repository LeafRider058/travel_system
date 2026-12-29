// src/ui/ai_chat_widget.h
// 现代旗舰双栏 AI 智游对话界面（会话历史 + 旅行顾问角色 + 可折叠 API 抽屉 + 原生气泡卡片 + 高德实景直达）
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>
#include <vector>

#include "aigc/llm_client.h"
#include "aigc/llm_stream.h"
#include "services/itinerary_agent.h"

namespace travel::ui {

// 供 AI 对话页一键投射到实景地图导航页的结构化行程包
struct AgentMapProjection {
    int siteIndex = -1;
    QString siteName;
    QString siteRegion;
    bool isCampus = false;
    double departHour = 9.0;
    int metricIndex = 2;  // 0=最短距离, 1=纯步行最快, 2=混合交通最快
    int startNode = -1;
    QVector<int> waypointNodes;
    QVector<int> fullPath;
    QVector<uint8_t> fullModes;
    double totalDistance = 0.0;
    double totalTravelSeconds = 0.0;
    QString summaryTitle;
    QString summaryMeta;
    QString stopSequenceText;
    ts::ItineraryConstraints constraints;
};

class AiChatWidget : public QWidget {
    Q_OBJECT

public:
    explicit AiChatWidget(QWidget* parent = nullptr);

    // 自动化演示：填入示例问题并展示现代对话气泡效果
    void runDemo();

signals:
    // 点击 AI 回复中的景点胶囊，直达应用二高德实景精准定位
    void navigateToSpotRequested(const QString& name,
                                 const QString& city,
                                 double wgsLat,
                                 double wgsLon,
                                 bool isCampus);
    // 保存配置后通知 AIGC 动画页自动同步密钥并智能识别视觉引擎
    void apiConfigSaved();
    // 可执行行程 Agent 求解完成，点击气泡按钮后一键投射至实景地图导航页
    void applyAgentPlanRequested(const travel::ui::AgentMapProjection& plan);

private slots:
    void onProviderChanged(int index);
    void onTestConnection();
    void onSaveConfig();
    void onSendMessage();
    void onNewSession();
    void onSessionSelected(int row);
    void onToggleSettingsDrawer();

    // 流式对话回调（全部在主线程，可以直接碰控件）
    void onStreamThinkingDelta(const QString& text);
    void onStreamDelta(const QString& text);
    void onStreamCompleted(const travel::aigc::ChatReply& reply);
    void onStreamFailed(const QString& message, int httpStatus, int elapsedMs);
    void onStreamRetrying(int attempt, int maxAttempts, const QString& reason);

private:
    struct ChatBubbleRecord {
        QString role;       // "user" / "assistant" / "error"
        QString badgeText;  // 模型名/来源徽标
        QString timeText;
        QString content;    // 正式回答正文
        QString thinkingContent;  // 深度思考/推理过程（独立折叠展示）
        int thinkingMs = 0;       // 思考耗时（毫秒）
        bool thinkingExpanded = false;  // 思考面板展开状态（历史默认收起）
        bool isStreaming = false;       // 是否为流式过渡气泡
        bool isQuotaZero = false;
        bool hasAgentPlan = false;
        AgentMapProjection agentPlan;
    };

    struct ChatSession {
        QString title;
        int personaIndex = 0;
        std::vector<ChatMessage> history;
        std::vector<ChatBubbleRecord> bubbles;
    };

    // appendBubbleWidget 的产出句柄：流式期间要持续更新思考面板、正文和徽标
    struct BubbleHandles {
        QWidget* row = nullptr;
        QLabel* badge = nullptr;
        QFrame* thinkingBox = nullptr;
        QPushButton* thinkingToggle = nullptr;
        QLabel* thinkingBody = nullptr;
        QLabel* body = nullptr;
    };

    void setupUi();
    QWidget* createLeftSidebar();
    QWidget* createWelcomeStage();
    void loadInitialConfig();
    aigc::ChatEndpointConfig currentConfig() const;
    void updateSideStatusCard();
    void renderActiveSession();
    BubbleHandles appendBubbleWidget(const ChatBubbleRecord& rec, int sessionBubbleIndex = -1);
    void scrollToBottom();
    QString buildLocalGroundedReply(const QString& userPrompt) const;
    QString buildSystemPromptWithContext(const QString& userPrompt) const;
    void selectPersona(int idx);
    void refreshSessionListUi();

    // 流式状态管理
    void beginStreamingBubble();
    void flushStreamBody();
    void updateStreamThinkingHeader(bool stillThinking);
    void discardStreamingBubble();
    void setBusyState(bool busy);
    ChatBubbleRecord makeErrorRecord(const travel::aigc::ChatReply& reply,
                                     const aigc::ChatEndpointConfig& cfg) const;

    // 左侧会话与角色栏
    QListWidget* sessionList_ = nullptr;
    QList<QPushButton*> personaButtons_;
    int activePersona_ = 0;

    // 顶部模型切换栏 & 可折叠 API 抽屉
    QComboBox* providerCombo_ = nullptr;
    QComboBox* modelCombo_ = nullptr;
    QPushButton* testConnBtn_ = nullptr;
    QPushButton* drawerToggleBtn_ = nullptr;
    QLabel* topStatusPill_ = nullptr;

    QFrame* settingsDrawer_ = nullptr;
    QLineEdit* baseUrlInput_ = nullptr;
    QLineEdit* apiKeyInput_ = nullptr;
    QCheckBox* showKeyCheck_ = nullptr;
    QPushButton* saveCfgBtn_ = nullptr;
    QLabel* connStatusLabel_ = nullptr;

    // 主对话气泡流区
    QScrollArea* chatScroll_ = nullptr;
    QWidget* chatStreamContainer_ = nullptr;
    QVBoxLayout* chatStreamLayout_ = nullptr;
    QWidget* welcomeStage_ = nullptr;

    // 底部悬浮输入栏
    QPushButton* agentModeBtn_ = nullptr;
    QLineEdit* promptInput_ = nullptr;
    QPushButton* sendBtn_ = nullptr;

    std::vector<ChatSession> sessions_;
    int activeSessionIdx_ = 0;

    // ---- 流式对话状态 ----
    aigc::LlmStreamSession* stream_ = nullptr;
    BubbleHandles streamBubble_;
    QString streamingText_;
    QString streamingThinking_;
    bool streamThinkingAutoCollapsed_ = false;
    bool streamThinkingUserToggled_ = false;
    QString lastUserPrompt_;
    bool lastRequestAgentMode_ = false;
    QElapsedTimer lastFlush_;
    bool flushScheduled_ = false;
    bool streaming_ = false;
};

}  // namespace travel::ui
