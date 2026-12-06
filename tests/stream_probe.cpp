// tests/stream_probe.cpp
// 流式链路手动验收工具（需要本地假服务，所以不进 ctest）。
//
// 它同时验证三件事，缺一不可：
//   1. 增量真的分批到达（不是等服务端发完才一次性给）
//   2. 累积文本与最终结果一致（没丢字、没重复）
//   3. 生成期间主线程空闲——用一个 50ms 心跳计时器盯着，
//      只要有一次心跳间隔超过 300ms 就判定为阻塞
//
// 用法：
//   python tools/fake_llm_server.py 18080
//   build/bin/stream_probe.exe
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <cstdio>
#include <vector>

#include "aigc/llm_stream.h"

using namespace travel;
using namespace travel::aigc;

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);

    ChatEndpointConfig cfg;
    // 本地假服务走 OpenAI 兼容协议，Key 填什么都行（服务端不校验）
    cfg.provider = ChatProvider::OpenAICompatible;
    cfg.apiBaseUrl = "http://127.0.0.1:18080/v1";
    cfg.modelName = "local-echo";
    cfg.apiKey = "sk-local-probe";

    std::vector<ChatMessage> history{{"user", "北京两日游怎么安排"}};

    LlmStreamSession session;

    QElapsedTimer wall;
    wall.start();

    int ticks = 0;
    int deltaCount = 0;
    qint64 lastTickAt = 0;
    bool mainThreadStalled = false;
    QString accumulated;
    bool finished = false;

    // 心跳：主线程空不空闲，看它能不能按时被调度
    QTimer heartbeat;
    heartbeat.setInterval(50);
    QObject::connect(&heartbeat, &QTimer::timeout, [&]() {
        ++ticks;
        const qint64 now = wall.elapsed();
        if (lastTickAt > 0 && (now - lastTickAt) > 300) {
            mainThreadStalled = true;
            std::fprintf(stderr, "[FAIL] 主线程被阻塞了 %lld ms\n",
                         static_cast<long long>(now - lastTickAt));
        }
        lastTickAt = now;
    });
    heartbeat.start();

    QObject::connect(&session, &LlmStreamSession::delta, [&](const QString& text) {
        ++deltaCount;
        accumulated += text;
        if (deltaCount == 1) {
            std::fprintf(stderr, "[INFO] 首段到达：%s（%lld ms 后）\n", qPrintable(text),
                         static_cast<long long>(wall.elapsed()));
        }
    });

    QObject::connect(&session, &LlmStreamSession::completed, [&](const ChatReply& reply) {
        heartbeat.stop();
        finished = true;
        std::fprintf(stderr, "\n[INFO] 完整回复：\n%s\n", qPrintable(accumulated));
        std::fprintf(stderr, "[INFO] 增量 %d 段 · 总耗时 %lld ms · 心跳 %d 次\n", deltaCount,
                     static_cast<long long>(wall.elapsed()), ticks);

        std::fprintf(stderr, "[%s] 增量分批到达（≥3 段）\n", deltaCount >= 3 ? "PASS" : "FAIL");
        std::fprintf(stderr, "[%s] 累积文本与最终结果一致\n",
                     accumulated == reply.replyText ? "PASS" : "FAIL");
        std::fprintf(stderr, "[%s] 生成期间主线程未被阻塞\n",
                     mainThreadStalled ? "FAIL" : "PASS");
        app.quit();
    });

    QObject::connect(&session, &LlmStreamSession::failed,
                     [&](const QString& msg, int status, int ms) {
                         heartbeat.stop();
                         finished = true;
                         std::fprintf(stderr, "[FAIL] 请求失败：%s（HTTP %d，%d ms）\n",
                                      qPrintable(msg), status, ms);
                         app.quit();
                     });

    QObject::connect(&session, &LlmStreamSession::retrying,
                     [&](int attempt, int maxAttempts, const QString& reason) {
                         std::fprintf(stderr, "[INFO] 重试 %d/%d：%s\n", attempt, maxAttempts,
                                      qPrintable(reason));
                     });

    if (!session.start(cfg, QStringLiteral("你是旅行顾问"), history)) {
        std::fprintf(stderr, "[FAIL] start() 拒绝：%s\n", qPrintable(session.startupError()));
        return 1;
    }

    QTimer::singleShot(20000, &app, [&]() {
        std::fprintf(stderr, "[FAIL] 20 秒内没有完成（卡在等待）\n");
        app.quit();
    });

    app.exec();
    return finished ? 0 : 1;
}
