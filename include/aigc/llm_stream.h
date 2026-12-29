// include/aigc/llm_stream.h
// 流式对话会话：把 LLM 请求从「同步死等」改成事件驱动。
//
// 为什么需要它：LlmClient::chat() 内部用 QEventLoop 死等网络，一次最长 45 秒。
// 在 UI 线程调用就是整窗冻结——拖不动、点不了、取消不了。而流式请求本身
// 天然是异步的（QNetworkReply 的 readyRead），只要不在两者之间套 QEventLoop，
// 主线程就一直是空闲的。
//
// 所有信号都在主线程触发（本对象不 moveToThread），UI 直接连即可。
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <string>
#include <vector>

#include "aigc/llm_client.h"

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace travel::aigc {

class LlmStreamSession : public QObject {
    Q_OBJECT

public:
    explicit LlmStreamSession(QObject* parent = nullptr);
    ~LlmStreamSession() override;

    // 发起请求。返回 false 表示配置本身不合法（例如缺 API Key / 模型名），
    // 此时不会发出任何信号，调用方读 startupError() 取原因。
    bool start(const ChatEndpointConfig& cfg,
               const QString& systemPrompt,
               const std::vector<ChatMessage>& history);

    bool isRunning() const { return reply_ != nullptr; }
    // 本次结果直接来自本地缓存（没有走网络）
    bool isCached() const { return cached_; }
    // 已累积的完整正文与思考文本（流式中途调用可拿到当前进度）
    QString accumulated() const { return accumulated_; }
    QString accumulatedThinking() const { return accumulatedThinking_; }
    int thinkingElapsedMs() const;
    QString startupError() const { return startupError_; }

public slots:
    // 用户主动停止。之后不再发出 delta / completed / failed。
    void cancel();

signals:
    // 深度思考/推理增量（如 DeepSeek reasoning_content / Claude thinking / Gemini thought / <think> 标签）
    void thinkingDelta(const QString& text);
    // 正式回答正文增量，可以直接 append 到正文累积串
    void delta(const QString& text);
    // 正常结束。reply.replyText 是完整正文，reply.thinkingText 是完整思考过程
    void completed(const ChatReply& reply);
    // 失败（重试耗尽或不可重试的错误）
    void failed(const QString& message, int httpStatus, int elapsedMs);
    // 正在退避重试，UI 可以提示「连接不稳定，正在重试 1/2」
    void retrying(int attempt, int maxAttempts, const QString& reason);

private slots:
    void onReadyRead();
    void onFinished();
    void onStalled();

private:
    void beginAttempt();
    void handleEvent(const QByteArray& event);
    void processBuffer();
    void emitThinkingChunk(const QString& text);
    void emitContentChunk(const QString& text);
    void feedRawContentWithTagFilter(const QString& chunk);
    void flushTagCarry();
    void finishWith(const ChatReply& reply);
    void finishWithError(const QString& message, int httpStatus);
    void teardownReply();
    void armStallTimer();

    QNetworkAccessManager* net_ = nullptr;
    QNetworkReply* reply_ = nullptr;
    QTimer* stallTimer_ = nullptr;
    QElapsedTimer clock_;
    QElapsedTimer thinkClock_;

    ChatEndpointConfig cfg_;
    QString systemPrompt_;
    std::vector<ChatMessage> history_;
    QString accumulated_;
    QString accumulatedThinking_;
    QByteArray buffer_;
    QByteArray rawTail_;  // 失败时用来提取服务端错误文案（限长）
    QString startupError_;

    // 流式内嵌思考标签（<think> / <thought> / <|thought|>）状态机
    bool inInlineThinkTag_ = false;
    QString inlineEndTag_;
    QString tagCarry_;
    bool thinkStarted_ = false;
    bool thinkFinished_ = false;
    int thinkingMs_ = 0;

    int attempt_ = 0;      // 已完成的尝试次数（0 表示还没发过）
    int retryCount_ = 0;   // 已重试次数
    int lastStatus_ = 0;
    bool cached_ = false;
    bool cancelled_ = false;
    bool finished_ = false;
    bool firstByteSeen_ = false;

    static constexpr int kMaxAttempts = 3;
};

}  // namespace travel::aigc
