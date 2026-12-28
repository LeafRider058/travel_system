#include "aigc/llm_stream.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

namespace travel::aigc {

namespace {

// 多久没收到任何字节就判定这条连接已经死了。
// 流式响应可能在生成中停顿，但超过 30 秒没有任何字节基本可以确定断了
// （Agent 侧心跳、服务端排队都不会这么久）。
constexpr int kStallTimeoutMs = 30000;

// 失败时保留多少原始字节用于提取服务端错误文案
constexpr int kRawTailLimit = 8192;

// 从错误响应里挖出人能看懂的那句话，逻辑与 llm_client.cpp 的
// extractApiErrorText 一致（那份在匿名 namespace 里，无法直接复用）
QString apiErrorText(const QByteArray& body) {
    if (body.isEmpty()) return QString();
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        return QString::fromUtf8(body.left(280));
    }
    const QJsonObject obj = doc.object();
    const QJsonValue ev = obj.value("error");
    if (ev.isObject()) {
        const QString msg = ev.toObject().value("message").toString();
        if (!msg.isEmpty()) return msg;
    }
    if (ev.isString()) return ev.toString();
    if (obj.value("message").isString()) return obj.value("message").toString();
    return QString::fromUtf8(body.left(280));
}

}  // namespace

LlmStreamSession::LlmStreamSession(QObject* parent) : QObject(parent) {
    net_ = new QNetworkAccessManager(this);
    stallTimer_ = new QTimer(this);
    stallTimer_->setSingleShot(true);
    connect(stallTimer_, &QTimer::timeout, this, &LlmStreamSession::onStalled);
}

LlmStreamSession::~LlmStreamSession() {
    // 析构时不能留着挂起的 reply——它会在管理器销毁后回调到已释放的对象
    cancelled_ = true;
    teardownReply();
}

bool LlmStreamSession::start(const ChatEndpointConfig& cfg,
                             const QString& systemPrompt,
                             const std::vector<ChatMessage>& history) {
    cfg_ = cfg;
    systemPrompt_ = systemPrompt;
    history_ = history;
    accumulated_.clear();
    buffer_.clear();
    rawTail_.clear();
    startupError_.clear();
    attempt_ = 0;
    retryCount_ = 0;
    lastStatus_ = 0;
    cached_ = false;
    cancelled_ = false;
    finished_ = false;
    firstByteSeen_ = false;

    const LlmClient::ChatHttpRequest built =
        LlmClient::buildChatHttpRequest(cfg_, systemPrompt_, history_, true);
    if (!built.error.isEmpty()) {
        startupError_ = built.error;
        return false;
    }

    // 先看缓存：同样的问题和上下文已经问过，就没必要再计费一次。
    // 命中时仍然异步发信号，否则调用方还没 connect 完就错过了。
    ChatReply cached;
    if (LlmClient::peekReplyCache(cfg_, systemPrompt_, history_, &cached)) {
        cached_ = true;
        clock_.start();
        QTimer::singleShot(0, this, [this, cached]() {
            if (cancelled_ || finished_) return;
            finished_ = true;
            accumulated_ = cached.replyText;
            emit delta(cached.replyText);
            emit completed(cached);
        });
        return true;
    }

    if (cfg_.provider == ChatProvider::WorkBuddyLocal) {
        const QString wbBase = cfg_.apiBaseUrl.empty()
                                   ? LlmClient::defaultBaseUrl(ChatProvider::WorkBuddyLocal)
                                   : QString::fromStdString(cfg_.apiBaseUrl).trimmed();
        QString bridgeErr;
        if (!LlmClient::ensureWorkBuddyBridgeRunning(wbBase, &bridgeErr)) {
            startupError_ = bridgeErr;
            return false;
        }
    }

    clock_.start();
    beginAttempt();
    return true;
}

void LlmStreamSession::beginAttempt() {
    if (cancelled_ || finished_) return;
    ++attempt_;

    const LlmClient::ChatHttpRequest built =
        LlmClient::buildChatHttpRequest(cfg_, systemPrompt_, history_, true);
    if (!built.error.isEmpty()) {
        finishWithError(built.error, 0);
        return;
    }

    reply_ = net_->post(built.request, built.payload);
    connect(reply_, &QNetworkReply::readyRead, this, &LlmStreamSession::onReadyRead);
    connect(reply_, &QNetworkReply::finished, this, &LlmStreamSession::onFinished);
    armStallTimer();
}

void LlmStreamSession::armStallTimer() {
    stallTimer_->start(kStallTimeoutMs);
}

void LlmStreamSession::onReadyRead() {
    if (cancelled_ || reply_ == nullptr) return;
    const QByteArray chunk = reply_->readAll();
    if (chunk.isEmpty()) return;
    firstByteSeen_ = true;
    armStallTimer();  // 收到数据就重置「连接已死」判定

    buffer_ += chunk;
    if (rawTail_.size() < kRawTailLimit) {
        rawTail_ += chunk.left(kRawTailLimit - rawTail_.size());
    }
    processBuffer();
}

void LlmStreamSession::processBuffer() {
    // SSE 事件以空行分隔；部分实现用 \r\n
    if (buffer_.contains('\r')) buffer_.replace("\r\n", "\n");

    int sep = 0;
    while ((sep = buffer_.indexOf("\n\n")) >= 0) {
        const QByteArray event = buffer_.left(sep);
        buffer_.remove(0, sep + 2);
        handleEvent(event);
    }

    // 保护：服务端若长时间不发空行，别把整个响应缓冲在内存里
    if (buffer_.size() > (1 << 20)) {
        handleEvent(buffer_);
        buffer_.clear();
    }
}

void LlmStreamSession::handleEvent(const QByteArray& event) {
    QByteArray payload;
    for (const QByteArray& rawLine : event.split('\n')) {
        QByteArray line = rawLine;
        if (line.endsWith('\r')) line.chop(1);
        // 只关心 data 行；event: / id: / retry: / 以冒号开头的注释一律跳过
        if (!line.startsWith("data:")) continue;
        line = line.mid(5);
        if (line.startsWith(' ')) line = line.mid(1);
        if (!payload.isEmpty()) payload += '\n';
        payload += line;
    }
    if (payload.isEmpty()) return;

    bool done = false;
    QString text;
    if (LlmClient::parseStreamDelta(cfg_.provider, payload, &text, &done)) {
        accumulated_ += text;
        emit delta(text);
    }

    // 收到明确的结束标记就自己收尾。
    // 有些服务端（尤其自建/中转）发完 [DONE] 并不关连接，如果这里死等
    // QNetworkReply::finished，会白等到 stall 超时——用户看到的是「回复完了
    // 但按钮还在转」的半分钟空转。
    if (done && !finished_ && !accumulated_.trimmed().isEmpty()) {
        ChatReply reply;
        reply.ok = true;
        reply.replyText = accumulated_;
        reply.elapsedMs = static_cast<int>(clock_.elapsed());
        reply.httpStatus = reply_ != nullptr
                               ? reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
                               : 0;
        reply.usedModel = LlmClient::buildChatHttpRequest(cfg_, systemPrompt_, history_, false).model;
        reply.retryCount = retryCount_;
        finishWith(reply);
    }
    // 注意：没有 done 标记的协议（Gemini 就只靠断流来结束）继续等 finished。
}

void LlmStreamSession::onFinished() {
    if (cancelled_ || finished_ || reply_ == nullptr) return;
    stallTimer_->stop();

    // 收尾：把没有以空行结束的残留事件也处理掉
    processBuffer();
    if (!buffer_.trimmed().isEmpty()) {
        handleEvent(buffer_);
        buffer_.clear();
    }

    const int status = reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    lastStatus_ = status;
    const bool netOk = (reply_->error() == QNetworkReply::NoError);
    const bool httpOk = (status >= 200 && status < 300);
    const int elapsed = static_cast<int>(clock_.elapsed());

    if (netOk && httpOk) {
        ChatReply reply;
        reply.ok = true;
        reply.replyText = accumulated_;
        reply.elapsedMs = elapsed;
        reply.httpStatus = status;
        reply.usedModel = LlmClient::buildChatHttpRequest(cfg_, systemPrompt_, history_, false).model;
        reply.retryCount = retryCount_;
        if (accumulated_.trimmed().isEmpty()) {
            reply.ok = false;
            reply.errorMessage = QStringLiteral("服务端返回了空回复（HTTP %1）").arg(status);
            finishWithError(reply.errorMessage, status);
            return;
        }
        finishWith(reply);
        return;
    }

    // ---- 失败：先判断值不值得重试 ----
    const QString detail = apiErrorText(rawTail_);
    QString reason = detail.isEmpty()
                         ? (status > 0 ? QStringLiteral("HTTP %1").arg(status)
                                       : reply_->errorString())
                         : QStringLiteral("HTTP %1 · %2").arg(status).arg(detail);

    // 本机 WorkBuddy 接入层未启动或不可用时快速返回可读提示，不盲目重试 3 次白等
    const bool workBuddyFastFail =
        (cfg_.provider == ChatProvider::WorkBuddyLocal && (status == 0 || status == 503));
    if (workBuddyFastFail && status == 0) {
        reason = QStringLiteral("无法连接本机 WorkBuddy 接入层，请确认接入层已启动且端口正常（%1）")
                     .arg(reply_->errorString());
    }

    // 已经吐出过内容就不能重试了：重试会让用户看到重复的半截回复。
    const bool canRetry = !workBuddyFastFail && accumulated_.isEmpty() &&
                          LlmClient::isRetryableStatus(status) && attempt_ < kMaxAttempts;

    teardownReply();

    if (canRetry) {
        ++retryCount_;
        emit retrying(attempt_ + 1, kMaxAttempts, reason);
        // 指数退避：400ms、800ms，用定时器而不是 msleep——这条路径跑在主线程上，
        // 阻塞在这里就等于把界面冻住，前功尽弃。
        const int delay = 400 << (attempt_ - 1);
        QTimer::singleShot(delay, this, [this]() { beginAttempt(); });
        return;
    }

    finishWithError(reason, status);
}

void LlmStreamSession::onStalled() {
    if (cancelled_ || finished_ || reply_ == nullptr) return;
    const QString reason = QStringLiteral("连接已 %1 秒没有任何数据，已断开")
                               .arg(kStallTimeoutMs / 1000);
    const bool canRetry = accumulated_.isEmpty() && attempt_ < kMaxAttempts;
    teardownReply();
    if (canRetry) {
        ++retryCount_;
        emit retrying(attempt_ + 1, kMaxAttempts, reason);
        const int delay = 400 << (attempt_ - 1);
        QTimer::singleShot(delay, this, [this]() { beginAttempt(); });
        return;
    }
    finishWithError(reason, lastStatus_);
}

void LlmStreamSession::teardownReply() {
    stallTimer_->stop();
    if (reply_ == nullptr) return;
    QNetworkReply* r = reply_;
    reply_ = nullptr;
    // 先断连接再删，避免 abort 触发的 finished 又回调进来
    disconnect(r, nullptr, this, nullptr);
    r->abort();
    r->deleteLater();
}

void LlmStreamSession::finishWith(const ChatReply& reply) {
    if (finished_) return;
    finished_ = true;
    teardownReply();
    // 流式拿到的结果也写回缓存，下次同样的提问直接命中
    if (!cached_ && reply.ok) {
        LlmClient::putReplyCache(cfg_, systemPrompt_, history_, reply);
    }
    emit completed(reply);
}

void LlmStreamSession::finishWithError(const QString& message, int httpStatus) {
    if (finished_) return;
    finished_ = true;
    teardownReply();
    emit failed(message, httpStatus, static_cast<int>(clock_.elapsed()));
}

void LlmStreamSession::cancel() {
    if (finished_) return;
    cancelled_ = true;
    finished_ = true;
    teardownReply();
}

}  // namespace travel::aigc
