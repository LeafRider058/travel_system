#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <string>
#include <vector>

#include "common/diary_types.h"

namespace travel::aigc {

struct ChatEndpointConfig {
    ChatProvider provider = ChatProvider::GoogleGemini;
    std::string apiBaseUrl;
    std::string modelName;
    std::string imageModelName;  // Gemini 原生生图模型（默认 gemini-2.5-flash-image）
    std::string apiKey;          // 优先读取本地 config/secrets.json 或环境变量（严禁硬编码）
    double temperature = 0.7;
};

struct ChatReply {
    bool ok = false;
    QString replyText;
    QString errorMessage;
    int httpStatus = 0;
    int elapsedMs = 0;
    QString usedModel;
};

struct ModelListResult {
    bool ok = false;
    QStringList models;
    QString message;
    int httpStatus = 0;
    int elapsedMs = 0;
};

class LlmClient {
public:
    static QString defaultBaseUrl(ChatProvider provider);
    static QString defaultModel(ChatProvider provider);
    static QStringList presetModels(ChatProvider provider);
    static QString providerDisplayName(ChatProvider provider);
    static bool providerRequiresApiKey(ChatProvider provider);
    static std::vector<ChatProvider> allChatProviders();

    // 密钥清洗（去除首尾空白、误粘贴的 Bearer 前缀、引号及零宽不可见字符）与官方地址判定
    static QString sanitizeApiKey(const QString& raw);
    static bool isOfficialDefaultBaseUrl(const QString& url);
    static QString buildZhipuJwtToken(const QString& apiKey);

    // 智能识别 API Key / Base URL 对应的对话与 AIGC 视觉引擎
    static bool detectChatProvider(const QString& apiKey,
                                   const QString& baseUrl,
                                   ChatProvider* outProvider,
                                   QString* outReason = nullptr);
    static bool detectAigcProvider(const QString& apiKey,
                                   const QString& baseUrl,
                                   AigcProvider* outProvider,
                                   QString* outReason = nullptr);
    static QString defaultAigcBaseUrl(AigcProvider provider);
    static QStringList presetAigcModels(AigcProvider provider);
    static QString aigcProviderDisplayName(AigcProvider provider);
    static ModelListResult listAigcModels(AigcProvider provider,
                                          const QString& baseUrl,
                                          const QString& apiKey);

    // 读取本地 config/secrets.json 或环境变量（GEMINI_API_KEY / ANTHROPIC_API_KEY / DEEPSEEK_API_KEY 等）
    static ChatEndpointConfig loadSavedConfig();
    // 保存到被 .gitignore 忽略的 config/secrets.json，供对话助手与 AIGC 动画共享
    static bool saveConfigToLocal(const ChatEndpointConfig& cfg);

    // REST URL 规范化构建（纯函数，支持单元测试）
    static QString buildGeminiGenerateUrl(const QString& baseUrl, const QString& model);
    static QString buildGeminiModelsUrl(const QString& baseUrl);
    static QString buildAnthropicMessagesUrl(const QString& baseUrl);
    static QString buildAnthropicModelsUrl(const QString& baseUrl);
    static QString buildOpenAiChatUrl(const QString& baseUrl);
    static QString buildOpenAiModelsUrl(const QString& baseUrl);

    // 响应解析（纯函数，支持离线单元测试）
    static bool parseGeminiTextResponse(const QByteArray& jsonBytes, QString* textOut, QString* errOut);
    static bool parseGeminiImageBase64(const QByteArray& jsonBytes,
                                       QByteArray* imgBytesOut,
                                       QString* mimeOut,
                                       QString* errOut);
    static bool parseAnthropicTextResponse(const QByteArray& jsonBytes, QString* textOut, QString* errOut);
    static bool parseOpenAiTextResponse(const QByteArray& jsonBytes, QString* textOut, QString* errOut);

    // 实时调用对话大模型（Google Gemini 原生 :generateContent 或 OpenAI 兼容 /chat/completions）
    static ChatReply chat(const ChatEndpointConfig& cfg,
                          const QString& systemPrompt,
                          const std::vector<ChatMessage>& history);

    // 测试 API Key 连通性并拉取真实可用模型列表
    static ModelListResult testConnectionAndListModels(const ChatEndpointConfig& cfg);

    // 调用 Google Gemini 原生图像生成（:generateContent + responseModalities: ["TEXT","IMAGE"]）
    static bool generateGeminiImage(const QString& baseUrl,
                                    const QString& model,
                                    const QString& apiKey,
                                    const QString& prompt,
                                    const QString& aspectRatio,
                                    const QString& savePath,
                                    QString* errOut = nullptr);
};

}  // namespace travel::aigc
