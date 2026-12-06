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
#include <QWidget>
#include <vector>

#include "aigc/llm_client.h"
#include "aigc/llm_stream.h"

namespace travel::ui {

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

private slots:
    void onProviderChanged(int index);
    void onTestConnection();
    void onSaveConfig();
    void onSendMessage();
    void onNewSession();
    void onSessionSelected(int row);
    void onToggleSettingsDrawer();

    // 流式对话回调（全部在主线程，可以直接碰控件）
    void onStreamDelta(const QString& text);
    void onStreamCompleted(const travel::aigc::ChatReply& reply);
    void onStreamFailed(const QString& message, int httpStatus, int elapsedMs);
    void onStreamRetrying(int attempt, int maxAttempts, const QString& reason);

private:
    struct ChatBubbleRecord {
        QString role;       // "user" / "assistant" / "error"
        QString badgeText;  // 模型名/来源徽标
        QString timeText;
        QString content;    // 原始文本
        bool isQuotaZero = false;
    };

    struct ChatSession {
        QString title;
        int personaIndex = 0;
        std::vector<ChatMessage> history;
        std::vector<ChatBubbleRecord> bubbles;
    };

    // appendBubbleWidget 的产出句柄：流式期间要持续更新正文和徽标
    struct BubbleHandles {
        QWidget* row = nullptr;
        QLabel* badge = nullptr;
        QLabel* body = nullptr;
    };

    void setupUi();
    QWidget* createLeftSidebar();
    QWidget* createWelcomeStage();
    void loadInitialConfig();
    aigc::ChatEndpointConfig currentConfig() const;
    void updateSideStatusCard();
    void renderActiveSession();
    BubbleHandles appendBubbleWidget(const ChatBubbleRecord& rec);
    void scrollToBottom();
    QString buildLocalGroundedReply(const QString& userPrompt) const;
    QString buildSystemPromptWithContext(const QString& userPrompt) const;
    void selectPersona(int idx);
    void refreshSessionListUi();

    // 流式状态管理
    void beginStreamingBubble();
    void flushStreamBody();
    void discardStreamingBubble();
    void setBusyState(bool busy);
    ChatBubbleRecord makeErrorRecord(const travel::aigc::ChatReply& reply,
                                     const aigc::ChatEndpointConfig& cfg) const;

    // 左侧会话与角色栏
    QListWidget* sessionList_ = nullptr;
    QList<QPushButton*> personaButtons_;
    QLabel* sideModelTitle_ = nullptr;
    QLabel* sideModelSub_ = nullptr;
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
    QLineEdit* promptInput_ = nullptr;
    QPushButton* sendBtn_ = nullptr;

    std::vector<ChatSession> sessions_;
    int activeSessionIdx_ = 0;

    // ---- 流式对话状态 ----
    aigc::LlmStreamSession* stream_ = nullptr;
    BubbleHandles streamBubble_;
    QString streamingText_;
    QElapsedTimer lastFlush_;
    bool flushScheduled_ = false;
    bool streaming_ = false;
};

}  // namespace travel::ui
