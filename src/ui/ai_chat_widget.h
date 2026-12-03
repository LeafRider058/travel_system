// src/ui/ai_chat_widget.h
// AI 智游对话助手：原生支持 Google Gemini API + DeepSeek / 通义千问 / 智谱 GLM / 硅基流动 / OpenAI 兼容
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QWidget>
#include <vector>

#include "aigc/llm_client.h"

namespace travel::ui {

class AiChatWidget : public QWidget {
    Q_OBJECT

public:
    explicit AiChatWidget(QWidget* parent = nullptr);

    // 自动化演示：填入示例问题并展示回复效果
    void runDemo();

signals:
    // 当对话中提及知名景点时，点击快捷胶囊直接跳转至应用二高德实景精准定位
    void navigateToSpotRequested(const QString& name,
                                 const QString& city,
                                 double wgsLat,
                                 double wgsLon,
                                 bool isCampus);

private slots:
    void onProviderChanged(int index);
    void onTestConnection();
    void onSaveConfig();
    void onSendMessage();
    void onClearChat();

private:
    void setupUi();
    void loadInitialConfig();
    aigc::ChatEndpointConfig currentConfig() const;
    void appendMessageHtml(const QString& htmlBlock);
    void renderWelcomeCard();
    void refreshDetectedSpotChips(const QString& text);
    QString buildLocalGroundedReply(const QString& userPrompt) const;
    QString buildSystemPromptWithContext(const QString& userPrompt) const;

    QComboBox* providerCombo_ = nullptr;
    QComboBox* modelCombo_ = nullptr;
    QLineEdit* baseUrlInput_ = nullptr;
    QLineEdit* apiKeyInput_ = nullptr;
    QCheckBox* showKeyCheck_ = nullptr;
    QPushButton* testConnBtn_ = nullptr;
    QPushButton* saveCfgBtn_ = nullptr;
    QLabel* connStatusLabel_ = nullptr;
    QLabel* topModeBadge_ = nullptr;

    QTextBrowser* chatView_ = nullptr;
    QHBoxLayout* spotChipsRow_ = nullptr;
    QWidget* spotChipsWrap_ = nullptr;
    QLineEdit* promptInput_ = nullptr;
    QPushButton* sendBtn_ = nullptr;

    std::vector<ChatMessage> history_;
    QStringList transcriptHtml_;
};

}  // namespace travel::ui
