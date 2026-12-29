#pragma once

#include <QByteArray>
#include <QNetworkRequest>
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
    QString thinkingText;  // 模型深度思考/推理过程（与正式回答正文分离）
    int thinkingMs = 0;    // 思考阶段耗时（毫秒）
    QString errorMessage;
    int httpStatus = 0;
    int elapsedMs = 0;
    QString usedModel;
    // 命中本地缓存（同样的 provider / 模型 / 温度 / 系统提示 / 对话历史）
    bool cacheHit = false;
    // 实际重试了几次才拿到结果（0 表示一次成功）
    int retryCount = 0;
};

struct StreamDelta {
    QString content;   // 正式回答正文增量
    QString thinking;  // 深度思考/推理增量
    bool done = false;
};

struct WorkBuddyBridgeSettings {
    QString baseUrl = QStringLiteral("http://127.0.0.1:18765/v1");
    QString proxyToken;
    QString chatModel;
    QString aigcModel;
    int timeoutMs = 60000;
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
    static WorkBuddyBridgeSettings loadWorkBuddyBridgeSettings();
    static bool ensureWorkBuddyBridgeRunning(const QString& baseUrl = QString(),
                                             QString* outError = nullptr,
                                             bool autoStart = true);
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

    // 响应解析（纯函数，支持离线单元测试；thinkingOut 可选，用于分离思考过程）
    static bool parseGeminiTextResponse(const QByteArray& jsonBytes,
                                        QString* textOut,
                                        QString* errOut,
                                        QString* thinkingOut = nullptr);
    static bool parseGeminiImageBase64(const QByteArray& jsonBytes,
                                       QByteArray* imgBytesOut,
                                       QString* mimeOut,
                                       QString* errOut);
    static bool parseAnthropicTextResponse(const QByteArray& jsonBytes,
                                           QString* textOut,
                                           QString* errOut,
                                           QString* thinkingOut = nullptr);
    static bool parseOpenAiTextResponse(const QByteArray& jsonBytes,
                                        QString* textOut,
                                        QString* errOut,
                                        QString* thinkingOut = nullptr);

    // 剥离内嵌在正文里的 <think>...</think> / <thought>...</thought> / <|thought|>...<|thought|> 思考块
    static void splitInlineThinking(const QString& raw,
                                    QString* thinkingOut,
                                    QString* contentOut);

    // 实时调用对话大模型（Google Gemini 原生 :generateContent 或 OpenAI 兼容 /chat/completions）
    static ChatReply chat(const ChatEndpointConfig& cfg,
                          const QString& systemPrompt,
                          const std::vector<ChatMessage>& history);

    // 测试 API Key 连通性并拉取真实可用模型列表
    static ModelListResult testConnectionAndListModels(const ChatEndpointConfig& cfg);

    // -----------------------------------------------------------------------
    // 对话请求构造（纯函数，供普通调用与流式调用共用）
    //
    // 抽出来的理由：chat() 与 LlmStreamSession 必须对三家协议生成完全一致的
    // 请求，否则「流式和非流式结果不一样」会变成长期排查负担。
    // streaming=true 时额外带 stream 参数（OpenAI 还带 stream_options）。
    // -----------------------------------------------------------------------
    struct ChatHttpRequest {
        QNetworkRequest request;
        QByteArray payload;
        QString model;
        QString apiKey;
        QString error;  // 非空表示配置不合法，request / payload 不可用
    };

    static ChatHttpRequest buildChatHttpRequest(const ChatEndpointConfig& cfg,
                                                const QString& systemPrompt,
                                                const std::vector<ChatMessage>& history,
                                                bool streaming);

    // 解析一条 SSE 负载里的增量文本（向后兼容旧接口：若无正文则回落输出思考片段）。
    static bool parseStreamDelta(ChatProvider provider,
                                 const QByteArray& jsonBytes,
                                 QString* textOut,
                                 bool* doneOut = nullptr);

    // 结构化解析一条 SSE 负载：将正文增量与思考/推理增量彻底分流。
    static bool parseStreamDeltaDetailed(ChatProvider provider,
                                         const QByteArray& jsonBytes,
                                         StreamDelta* out);

    // 是否值得重试：限流 / 服务端 5xx / 网络层错误值得；
    // 鉴权失败、参数错误、余额不足重试多少次都一样，不浪费用户时间。
    static bool isRetryableStatus(int httpStatus);

    // 回复缓存：按 provider + model + 温度 + 系统提示 + 对话历史 计算键。
    // 命中时直接返回上次结果——不计费、不等待、断网也能重看。
    static void clearReplyCache();
    static int replyCacheSize();

    // 缓存直读 / 直写。流式路径与普通路径共用同一份缓存：
    // 流式成功后写回，所以「先流式问过，再普通调用」也能命中。
    static bool peekReplyCache(const ChatEndpointConfig& cfg,
                               const QString& systemPrompt,
                               const std::vector<ChatMessage>& history,
                               ChatReply* out);
    static void putReplyCache(const ChatEndpointConfig& cfg,
                              const QString& systemPrompt,
                              const std::vector<ChatMessage>& history,
                              const ChatReply& reply);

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
