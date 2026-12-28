// tests/workbuddy_probe.cpp
// 本机 WorkBuddy 反向代理接入层端到端验证探针（不进默认离线 ctest）。
//
// 验证范围：
//   1. Chat: testConnectionAndListModels() 拉取本机 WorkBuddy 可用模型列表
//   2. Chat: LlmStreamSession SSE 流式回复（增量分批到达、主线程未阻塞）
//   3. Chat: LlmClient::chat() 非流式回复
//   4. AIGC: AigcAnimator::generateAiAnimation() 通过 WorkBuddyLocal 调用指定模型
//   5. Error: 错误模型名 / 接入层不可达 时两处均返回可读错误且不崩溃
//
// 用法：
//   workbuddy_probe.exe [--base-url http://127.0.0.1:18765/v1] [--model <id>] [--token <tok>]
//                       [--mode all|chat|aigc|error-only]
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QString>
#include <QTimer>
#include <cstdio>
#include <vector>

#include "aigc/aigc_animator.h"
#include "aigc/llm_client.h"
#include "aigc/llm_stream.h"

using namespace travel;
using namespace travel::aigc;

namespace {

int gFailures = 0;

void check(bool ok, const char* label, const QString& detail = QString()) {
    if (ok) {
        std::fprintf(stdout, "[PASS] %s%s%s\n", label, detail.isEmpty() ? "" : " | ", qPrintable(detail));
    } else {
        ++gFailures;
        std::fprintf(stdout, "[FAIL] %s%s%s\n", label, detail.isEmpty() ? "" : " | ", qPrintable(detail));
    }
    std::fflush(stdout);
}

QString argValue(const QStringList& args, const QString& flag, const QString& fallback = QString()) {
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == flag && i + 1 < args.size()) return args[i + 1];
        if (args[i].startsWith(flag + QLatin1Char('='))) return args[i].mid(flag.size() + 1);
    }
    return fallback;
}

bool runStreamCheck(const ChatEndpointConfig& cfg, bool expectOk, QString* outError = nullptr, int* outDeltas = nullptr) {
    QEventLoop loop;
    LlmStreamSession session;
    QElapsedTimer wall;
    wall.start();

    int deltaCount = 0;
    bool stalled = false;
    qint64 lastTick = 0;
    QString accumulated;
    bool ok = false;
    QString errMsg;

    QTimer heartbeat;
    heartbeat.setInterval(50);
    QObject::connect(&heartbeat, &QTimer::timeout, &loop, [&]() {
        const qint64 now = wall.elapsed();
        if (lastTick > 0 && (now - lastTick) > 350) stalled = true;
        lastTick = now;
    });
    heartbeat.start();

    QObject::connect(&session, &LlmStreamSession::delta, &loop, [&](const QString& text) {
        ++deltaCount;
        accumulated += text;
    });
    QObject::connect(&session, &LlmStreamSession::completed, &loop, [&](const ChatReply& reply) {
        heartbeat.stop();
        ok = reply.ok && !reply.replyText.trimmed().isEmpty();
        if (reply.ok && !stalled) {
            std::fprintf(stdout, "[INFO] stream deltas=%d elapsed=%dms preview=\"%s\"\n",
                         deltaCount, reply.elapsedMs, qPrintable(reply.replyText.left(80).simplified()));
        }
        loop.quit();
    });
    QObject::connect(&session, &LlmStreamSession::failed, &loop, [&](const QString& msg, int status, int ms) {
        heartbeat.stop();
        ok = false;
        errMsg = QStringLiteral("(HTTP %1, %2ms) %3").arg(status).arg(ms).arg(msg);
        loop.quit();
    });

    if (!session.start(cfg, QStringLiteral("你是简洁的旅行助手。"), {{"user", "用一句话介绍北京故宫。"}})) {
        errMsg = session.startupError();
        if (outError) *outError = errMsg;
        return !expectOk && !errMsg.trimmed().isEmpty();
    }

    QTimer::singleShot(45000, &loop, [&]() {
        errMsg = QStringLiteral("45 秒超时");
        session.cancel();
        loop.quit();
    });
    loop.exec();

    if (outError) *outError = errMsg;
    if (outDeltas) *outDeltas = deltaCount;
    if (expectOk) {
        return ok && !stalled;
    }
    return !ok && !errMsg.trimmed().isEmpty();
}

DiaryEntry sampleDiary() {
    DiaryEntry d;
    d.id = 9999;
    d.title = "故宫初雪漫记";
    d.destination = "故宫";
    d.content = "清晨从午门步入故宫，红墙白雪相映成趣。登上景山万春亭，整座紫禁城金瓦银装尽收眼底。";
    return d;
}

}  // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();

    const QString baseUrl = argValue(args, QStringLiteral("--base-url"),
                                     LlmClient::loadWorkBuddyBridgeSettings().baseUrl);
    const QString model = argValue(args, QStringLiteral("--model"), QStringLiteral("deepseek-v4.1-flash"));
    const QString token = argValue(args, QStringLiteral("--token"),
                                   LlmClient::loadWorkBuddyBridgeSettings().proxyToken);
    const QString mode = argValue(args, QStringLiteral("--mode"), QStringLiteral("all")).toLower();

    std::fprintf(stdout, "[INFO] baseUrl=%s model=%s mode=%s\n",
                 qPrintable(baseUrl), qPrintable(model), qPrintable(mode));
    std::fflush(stdout);

    ChatEndpointConfig chatCfg;
    chatCfg.provider = ChatProvider::WorkBuddyLocal;
    chatCfg.apiBaseUrl = baseUrl.toStdString();
    chatCfg.modelName = model.toStdString();
    chatCfg.apiKey = token.toStdString();

    LlmEndpointConfig aigcCfg;
    aigcCfg.provider = AigcProvider::WorkBuddyLocal;
    aigcCfg.apiBaseUrl = baseUrl.toStdString();
    aigcCfg.modelName = model.toStdString();
    aigcCfg.apiKey = token.toStdString();

    const DiaryEntry diary = sampleDiary();

    if (mode == QLatin1String("error-only")) {
        QString chatErr;
        int deltas = 0;
        const bool chatGotReadableErr = runStreamCheck(chatCfg, false, &chatErr, &deltas);
        check(chatGotReadableErr, "Chat error path returns readable error without crash", chatErr);

        const AigcAnimationResult aigcRes =
            AigcAnimator::generateAiAnimation(diary, "电影写实", aigcCfg);
        check(!aigcRes.usedRemoteAi && !aigcRes.errorMessage.empty(),
              "AIGC error path returns readable error without crash",
              QString::fromStdString(aigcRes.providerSummary + " | " + aigcRes.errorMessage));
        return gFailures == 0 ? 0 : 1;
    }

    if (mode == QLatin1String("all") || mode == QLatin1String("chat")) {
        const ModelListResult listRes = LlmClient::testConnectionAndListModels(chatCfg);
        check(listRes.ok && !listRes.models.isEmpty(),
              "Chat /v1/models connectivity",
              QStringLiteral("%1 (count=%2)").arg(listRes.message).arg(listRes.models.size()));

        QString streamErr;
        int deltas = 0;
        const bool streamOk = runStreamCheck(chatCfg, true, &streamErr, &deltas);
        check(streamOk && deltas >= 1,
              "Chat streaming SSE via LlmStreamSession",
              streamOk ? QStringLiteral("deltas=%1").arg(deltas) : streamErr);

        // 非流式调用（使用不同问题避免命中刚刚的流式缓存）
        const ChatReply syncReply = LlmClient::chat(
            chatCfg, QStringLiteral("你是简洁的旅行助手。"),
            {{"user", "用一句话介绍杭州西湖。"}});
        check(syncReply.ok && !syncReply.replyText.trimmed().isEmpty(),
              "Chat non-streaming via LlmClient::chat",
              syncReply.ok ? syncReply.replyText.left(80).simplified() : syncReply.errorMessage);
    }

    if (mode == QLatin1String("all") || mode == QLatin1String("aigc")) {
        const ModelListResult aigcListRes =
            LlmClient::listAigcModels(AigcProvider::WorkBuddyLocal, baseUrl, token);
        check(aigcListRes.ok && !aigcListRes.models.isEmpty(),
              "AIGC /v1/models connectivity",
              QStringLiteral("%1 (count=%2)").arg(aigcListRes.message).arg(aigcListRes.models.size()));

        const AigcAnimationResult aigcRes =
            AigcAnimator::generateAiAnimation(diary, "电影写实", aigcCfg);
        check(aigcRes.usedRemoteAi && aigcRes.errorMessage.empty(),
              "AIGC storyboard/media via WorkBuddyLocal",
              QString::fromStdString(aigcRes.providerSummary));
        if (!aigcRes.frames.empty()) {
            std::fprintf(stdout, "[INFO] AIGC frame[0] title=\"%s\" narration=\"%s\"\n",
                         aigcRes.frames[0].sceneTitle.c_str(),
                         aigcRes.frames[0].narration.c_str());
        }
    }

    if (mode == QLatin1String("all")) {
        // 错误模型名异常路径验证
        ChatEndpointConfig badChat = chatCfg;
        badChat.modelName = "invalid-model-not-exist-404";
        QString badChatErr;
        check(runStreamCheck(badChat, false, &badChatErr),
              "Chat invalid model returns readable error",
              badChatErr);

        LlmEndpointConfig badAigc = aigcCfg;
        badAigc.modelName = "invalid-model-not-exist-404";
        const AigcAnimationResult badAigcRes =
            AigcAnimator::generateAiAnimation(diary, "电影写实", badAigc);
        check(!badAigcRes.usedRemoteAi && !badAigcRes.errorMessage.empty(),
              "AIGC invalid model returns readable error",
              QString::fromStdString(badAigcRes.providerSummary + " | " + badAigcRes.errorMessage));
    }

    std::fprintf(stdout, "[SUMMARY] failures=%d\n", gFailures);
    return gFailures == 0 ? 0 : 1;
}
