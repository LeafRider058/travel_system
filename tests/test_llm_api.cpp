// tests/test_llm_api.cpp
// 全主流大模型接口协议单元测试（Google Gemini 原生 / Anthropic Claude 原生 / OpenAI 兼容 17 家厂商）
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QString>
#include <cassert>
#include <iostream>

#include "aigc/aigc_animator.h"
#include "aigc/llm_client.h"

using namespace travel;
using namespace travel::aigc;

static void testAllProviderPresetsAndUrls() {
    const auto providers = LlmClient::allChatProviders();
    assert(providers.size() == 18);
    for (ChatProvider p : providers) {
        assert(!LlmClient::defaultBaseUrl(p).isEmpty());
        assert(!LlmClient::defaultModel(p).isEmpty());
        assert(!LlmClient::presetModels(p).isEmpty());
        assert(!LlmClient::providerDisplayName(p).isEmpty());
    }
    // 本地 Ollama 与本机 WorkBuddy 接入层允许免 Key 直连，其余云厂商需要 Key
    assert(!LlmClient::providerRequiresApiKey(ChatProvider::OllamaLocal));
    assert(!LlmClient::providerRequiresApiKey(ChatProvider::WorkBuddyLocal));
    assert(LlmClient::providerRequiresApiKey(ChatProvider::GoogleGemini));
    assert(LlmClient::providerRequiresApiKey(ChatProvider::AnthropicClaude));

    // 1. Google Gemini 原生 URL 构建与反代兼容
    assert(LlmClient::buildGeminiGenerateUrl("https://generativelanguage.googleapis.com", "gemini-2.5-flash") ==
           "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent");
    assert(LlmClient::buildGeminiGenerateUrl("https://my-proxy.example.com/v1beta/", "models/gemini-2.5-flash-image") ==
           "https://my-proxy.example.com/v1beta/models/gemini-2.5-flash-image:generateContent");
    assert(LlmClient::buildGeminiModelsUrl("https://generativelanguage.googleapis.com/") ==
           "https://generativelanguage.googleapis.com/v1beta/models");

    // 2. Anthropic Claude 原生 URL 构建
    assert(LlmClient::buildAnthropicMessagesUrl("https://api.anthropic.com") ==
           "https://api.anthropic.com/v1/messages");
    assert(LlmClient::buildAnthropicMessagesUrl("https://claude-proxy.example.com/v1/") ==
           "https://claude-proxy.example.com/v1/messages");
    assert(LlmClient::buildAnthropicModelsUrl("https://api.anthropic.com") ==
           "https://api.anthropic.com/v1/models");

    // 3. OpenAI 兼容 URL 构建（覆盖 /v1 /v2 /v3 /v4 与无版本后缀中转站）
    assert(LlmClient::buildOpenAiChatUrl("https://api.deepseek.com/v1") ==
           "https://api.deepseek.com/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://dashscope.aliyuncs.com/compatible-mode/v1/") ==
           "https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://ark.cn-beijing.volces.com/api/v3") ==
           "https://ark.cn-beijing.volces.com/api/v3/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://qianfan.baidubce.com/v2") ==
           "https://qianfan.baidubce.com/v2/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://open.bigmodel.cn/api/paas/v4") ==
           "https://open.bigmodel.cn/api/paas/v4/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://api.hunyuan.cloud.tencent.com/v1") ==
           "https://api.hunyuan.cloud.tencent.com/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://api.moonshot.cn/v1") ==
           "https://api.moonshot.cn/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("http://localhost:11434/v1") ==
           "http://localhost:11434/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://relay.example.com") ==
           "https://relay.example.com/v1/chat/completions");
    assert(LlmClient::buildOpenAiModelsUrl("https://ark.cn-beijing.volces.com/api/v3") ==
           "https://ark.cn-beijing.volces.com/api/v3/models");
    std::cout << "[PASS] All 17 providers presets & Gemini/Claude/OpenAI URL builders\n";
}

static void testGeminiTextAndImageParsing() {
    const QByteArray okJson = R"({
        "candidates": [{
            "content": {
                "role": "model",
                "parts": [
                    {"text": "第一天：上午游故宫博物院"},
                    {"text": "下午登景山俯瞰紫禁城全景"}
                ]
            }
        }]
    })";
    QString text, err;
    assert(LlmClient::parseGeminiTextResponse(okJson, &text, &err));
    assert(text.contains("故宫博物院") && text.contains("景山"));

    const QByteArray errJson = R"({"error":{"code":400,"message":"API key not valid.","status":"INVALID_ARGUMENT"}})";
    assert(!LlmClient::parseGeminiTextResponse(errJson, &text, &err));
    assert(err.contains("API key not valid"));

    QByteArray rawPayload(600, 'G');
    QByteArray imgJson =
        "{\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":["
        "{\"inlineData\":{\"mimeType\":\"image/png\",\"data\":\"" +
        rawPayload.toBase64() + "\"}}]}}]}";
    QByteArray decoded;
    QString mime;
    assert(LlmClient::parseGeminiImageBase64(imgJson, &decoded, &mime, &err));
    assert(decoded == rawPayload && mime == "image/png");
    std::cout << "[PASS] Gemini text & native IMAGE inlineData parser\n";
}

static void testAnthropicClaudeParsing() {
    const QByteArray okJson = R"({
        "id": "msg_01XYZ",
        "type": "message",
        "role": "assistant",
        "content": [
            {"type": "text", "text": "建议先游西湖苏堤，再乘手划船前往三潭印月。"}
        ]
    })";
    QString text, err;
    assert(LlmClient::parseAnthropicTextResponse(okJson, &text, &err));
    assert(text.contains("三潭印月"));

    const QByteArray errJson = R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})";
    assert(!LlmClient::parseAnthropicTextResponse(errJson, &text, &err));
    assert(err.contains("invalid x-api-key"));
    std::cout << "[PASS] Anthropic Claude native Messages API parser\n";
}

static void testOpenAiAndReasoningParsing() {
    const QByteArray okJson = R"({
        "choices": [{
            "index": 0,
            "message": {"role": "assistant", "content": "推荐从北宫门进入颐和园，不走回头路。"}
        }]
    })";
    QString text, err;
    assert(LlmClient::parseOpenAiTextResponse(okJson, &text, &err));
    assert(text.contains("颐和园"));

    // 兼容 DeepSeek-R1 / GLM-Z1 等推理模型仅返回 reasoning_content 的边界情况
    const QByteArray reasonJson = R"({
        "choices": [{
            "index": 0,
            "message": {"role": "assistant", "content": "", "reasoning_content": "先走云谷索道上黄山后山最省体力。"}
        }]
    })";
    assert(LlmClient::parseOpenAiTextResponse(reasonJson, &text, &err));
    assert(text.contains("云谷索道"));

    const QByteArray errJson = R"({"error":{"message":"Incorrect API key provided"}})";
    assert(!LlmClient::parseOpenAiTextResponse(errJson, &text, &err));
    assert(err.contains("Incorrect API key"));
    std::cout << "[PASS] OpenAI & reasoning model JSON parser\n";
}

static void testSmartProviderDetection() {
    ChatProvider cp{};
    QString why;
    assert(LlmClient::detectChatProvider("AIzaSyTestKey1234567890", "", &cp, &why) &&
           cp == ChatProvider::GoogleGemini);
    assert(LlmClient::detectChatProvider("sk-ant-api03-abcdef", "", &cp, &why) &&
           cp == ChatProvider::AnthropicClaude);
    assert(LlmClient::detectChatProvider("bce-v3/ALTAK-123/456", "", &cp, &why) &&
           cp == ChatProvider::BaiduQianfan);
    assert(LlmClient::detectChatProvider("", "http://localhost:11434/v1", &cp, &why) &&
           cp == ChatProvider::OllamaLocal);
    assert(LlmClient::detectChatProvider("", "http://127.0.0.1:18765/v1", &cp, &why) &&
           cp == ChatProvider::WorkBuddyLocal);
    assert(LlmClient::detectAigcProvider("", "http://127.0.0.1:18765/v1", &ap, &why) &&
           ap == AigcProvider::WorkBuddyLocal);
    assert(LlmClient::detectChatProvider("sk-xxx", "https://ark.cn-beijing.volces.com/api/v3", &cp, &why) &&
           cp == ChatProvider::VolcengineDoubao);

    AigcProvider ap{};
    assert(LlmClient::detectAigcProvider("AIzaSyTestKey1234567890", "", &ap, &why) &&
           ap == AigcProvider::GeminiNativeImage);
    assert(LlmClient::detectAigcProvider("sk-xxx", "https://dashscope.aliyuncs.com/api/v1", &ap, &why) &&
           ap == AigcProvider::DashScopeWanx);
    assert(LlmClient::detectAigcProvider("sk-xxx", "https://ark.cn-beijing.volces.com/api/v3", &ap, &why) &&
           ap == AigcProvider::VolcengineSeedream);
    assert(LlmClient::detectAigcProvider("sk-xxx", "https://api.siliconflow.cn/v1", &ap, &why) &&
           ap == AigcProvider::SiliconFlowFlux);
    assert(LlmClient::detectAigcProvider("", "", &ap, &why) &&
           ap == AigcProvider::PollinationsFreeAI);
    assert(!LlmClient::presetAigcModels(AigcProvider::GeminiNativeImage).isEmpty());

    // 密钥清洗（去 Bearer、空格、零宽字符、引号）与智谱 JWT 签发校验
    const QString dirtyZhipu = QString::fromUtf8(" \"Bearer 0123456789abcdef0123456789abcdef.AbCdEfGhIjKlMnOp\xE2\x80\x8B\" \n");
    const QString cleanZhipu = LlmClient::sanitizeApiKey(dirtyZhipu);
    assert(cleanZhipu == "0123456789abcdef0123456789abcdef.AbCdEfGhIjKlMnOp");
    const QString jwt = LlmClient::buildZhipuJwtToken(cleanZhipu);
    assert(jwt.split('.').size() == 3);

    // 关键回归测试：当输入框残留旧的 Gemini 官方地址时，粘贴新智谱 Key 必须准确切换至智谱（防止发错域名引发 HTTP 401！）
    assert(LlmClient::detectChatProvider(cleanZhipu, "https://generativelanguage.googleapis.com", &cp, &why) &&
           cp == ChatProvider::ZhipuGlm);
    assert(LlmClient::detectAigcProvider(cleanZhipu, "https://generativelanguage.googleapis.com", &ap, &why) &&
           ap == AigcProvider::ZhipuCogVideoX);
    assert(LlmClient::isOfficialDefaultBaseUrl("https://generativelanguage.googleapis.com"));
    assert(!LlmClient::isOfficialDefaultBaseUrl("https://my-custom-relay.example.com/v1"));
    std::cout << "[PASS] Smart Chat & AIGC provider auto-detection & Zhipu auth regression tests\n";
}

namespace {

int gStreamFailures = 0;

// 这里不用 assert：Release 构建会把 assert 整个裁掉，测试静默通过，等于没测。
void check(bool ok, const char* what) {
    if (ok) {
        std::cout << "[PASS] " << what << "\n";
    } else {
        ++gStreamFailures;
        std::cout << "[FAIL] " << what << "\n";
    }
}

}  // namespace

// SSE 增量解析 + 流式请求构造 + 回复缓存
static void testStreamDeltaAndCache() {
    QString t;
    bool done = false;

    // 1. OpenAI 兼容协议：choices[0].delta.content
    check(LlmClient::parseStreamDelta(ChatProvider::OpenAI,
                                      R"({"choices":[{"delta":{"content":"你好"}}]})", &t, &done) &&
              t == QStringLiteral("你好") && !done,
          "OpenAI delta extraction");

    // 2. Gemini：一条事件可能带多个 part，必须拼起来（漏掉会丢字）
    t.clear();
    check(LlmClient::parseStreamDelta(
              ChatProvider::GoogleGemini,
              R"({"candidates":[{"content":{"parts":[{"text":"故宫"},{"text":"很好"}]}}]})",
              &t, &done) &&
              t == QStringLiteral("故宫很好"),
          "Gemini delta merges multiple parts");

    // 3. Anthropic：只有 content_block_delta 才带正文
    t.clear();
    check(LlmClient::parseStreamDelta(
              ChatProvider::AnthropicClaude,
              R"({"type":"content_block_delta","delta":{"type":"text_delta","text":"天坛"}})",
              &t, &done) &&
              t == QStringLiteral("天坛"),
          "Anthropic text_delta extraction");

    // 4. 结束标记
    done = false;
    check(!LlmClient::parseStreamDelta(ChatProvider::OpenAI, "[DONE]", &t, &done) && done,
          "OpenAI [DONE] recognized");
    done = false;
    check(!LlmClient::parseStreamDelta(ChatProvider::AnthropicClaude,
                                       R"({"type":"message_stop"})", &t, &done) &&
              done,
          "Anthropic message_stop recognized");

    // 5. 元事件不产出文本
    t.clear();
    done = false;
    check(!LlmClient::parseStreamDelta(ChatProvider::AnthropicClaude,
                                       R"({"type":"message_start","message":{}})", &t, &done) &&
              t.isEmpty(),
          "Anthropic message_start yields no text");

    // 6. 非 JSON 垃圾行不能崩
    check(!LlmClient::parseStreamDelta(ChatProvider::OpenAI, "ping", &t, &done),
          "garbage line ignored without crash");

    // ---- 流式请求构造 ----
    ChatEndpointConfig cfg;
    cfg.provider = ChatProvider::OpenAI;
    cfg.apiBaseUrl = "https://api.deepseek.com/v1";
    cfg.modelName = "deepseek-chat";
    cfg.apiKey = "sk-test";
    std::vector<ChatMessage> hist{{"user", "北京两日游"}};

    const auto plain = LlmClient::buildChatHttpRequest(cfg, "sys", hist, false);
    const auto streaming = LlmClient::buildChatHttpRequest(cfg, "sys", hist, true);
    check(plain.error.isEmpty() && !plain.payload.contains("\"stream\""),
          "non-streaming payload omits stream flag");
    check(streaming.payload.contains("\"stream\":true"),
          "streaming OpenAI-compatible payload sets stream=true");

    cfg.provider = ChatProvider::GoogleGemini;
    cfg.apiBaseUrl = "https://generativelanguage.googleapis.com";
    cfg.modelName = "gemini-2.5-flash";
    const auto gstream = LlmClient::buildChatHttpRequest(cfg, "sys", hist, true);
    check(gstream.request.url().toString().contains(":streamGenerateContent"),
          "Gemini streaming URL uses :streamGenerateContent");
    check(gstream.request.url().toString().contains("alt=sse"),
          "Gemini streaming URL requests SSE");

    cfg.provider = ChatProvider::AnthropicClaude;
    cfg.apiBaseUrl = "https://api.anthropic.com";
    cfg.modelName = "claude-sonnet-4";
    const auto astream = LlmClient::buildChatHttpRequest(cfg, "sys", hist, true);
    check(astream.payload.contains("\"stream\":true"),
          "Anthropic payload sets stream=true");

    // 缺 Key 必须在本地拦住，不能把空 Key 发出去
    cfg.provider = ChatProvider::GoogleGemini;
    cfg.apiKey.clear();
    check(!LlmClient::buildChatHttpRequest(cfg, "sys", hist, true).error.isEmpty(),
          "missing API key rejected before any network call");
    cfg.apiKey = "sk-test";

    // WorkBuddyLocal 免 Key 请求构造 & 推理模型 delta.reasoning_content 兼容
    ChatEndpointConfig wbCfg;
    wbCfg.provider = ChatProvider::WorkBuddyLocal;
    wbCfg.apiBaseUrl = "http://127.0.0.1:18765/v1";
    wbCfg.modelName = "deepseek-v4.1-flash";
    const auto wbReq = LlmClient::buildChatHttpRequest(wbCfg, "sys", hist, true);
    check(wbReq.error.isEmpty() && wbReq.request.url().toString() == "http://127.0.0.1:18765/v1/chat/completions",
          "WorkBuddyLocal allows empty apiKey and targets local bridge");

    t.clear();
    done = false;
    check(LlmClient::parseStreamDelta(ChatProvider::WorkBuddyLocal,
                                      R"({"choices":[{"delta":{"reasoning_content":"思考中"}}]})", &t, &done) &&
              t == QStringLiteral("思考中"),
          "WorkBuddyLocal stream delta extracts reasoning_content");

    // 思考过程与正式回答正文分离（OpenAI/DeepSeek、Gemini thought、Anthropic thinking_delta、内嵌标签）
    {
        StreamDelta sd;
        check(LlmClient::parseStreamDeltaDetailed(
                  ChatProvider::DeepSeek,
                  R"({"choices":[{"delta":{"reasoning_content":"先查路网","content":"建议走苏堤"}}]})",
                  &sd) &&
                  sd.thinking == QStringLiteral("先查路网") &&
                  sd.content == QStringLiteral("建议走苏堤"),
              "OpenAI/DeepSeek separates reasoning_content and content");

        check(LlmClient::parseStreamDeltaDetailed(
                  ChatProvider::GoogleGemini,
                  R"({"candidates":[{"content":{"parts":[{"text":"内部推理","thought":true},{"text":"正式结论"}]}}]})",
                  &sd) &&
                  sd.thinking == QStringLiteral("内部推理") &&
                  sd.content == QStringLiteral("正式结论"),
              "Gemini separates thought=true part from answer text");

        check(LlmClient::parseStreamDeltaDetailed(
                  ChatProvider::AnthropicClaude,
                  R"({"type":"content_block_delta","delta":{"type":"thinking_delta","thinking":"分析路线"}})",
                  &sd) &&
                  sd.thinking == QStringLiteral("分析路线") && sd.content.isEmpty(),
              "Anthropic separates thinking_delta");

        QString th, ans;
        LlmClient::splitInlineThinking(
            QStringLiteral("<think>先比较步行与电瓶车耗时</think>\n推荐乘坐电瓶车直达观景台。"),
            &th, &ans);
        check(th == QStringLiteral("先比较步行与电瓶车耗时") &&
                  ans == QStringLiteral("推荐乘坐电瓶车直达观景台。"),
              "splitInlineThinking separates <think> block from body");

        QString respTxt, respThink, respErr;
        const QByteArray dsFull =
            R"({"choices":[{"message":{"role":"assistant","reasoning_content":"深度推理步骤","content":"最终路线建议"}}]})";
        check(LlmClient::parseOpenAiTextResponse(dsFull, &respTxt, &respErr, &respThink) &&
                  respThink == QStringLiteral("深度推理步骤") &&
                  respTxt == QStringLiteral("最终路线建议"),
              "parseOpenAiTextResponse separates reasoning_content and content");
    }

    // WorkBuddy 接入层自动拉起边界校验（纯离线：非回环地址直接放行；autoStart=false 且端口未监听返回可读错误）
    QString bridgeErr;
    check(LlmClient::ensureWorkBuddyBridgeRunning(QStringLiteral("https://example.invalid/v1"), &bridgeErr, false),
          "ensureWorkBuddyBridgeRunning skips non-loopback endpoints");
    bridgeErr.clear();
    check(!LlmClient::ensureWorkBuddyBridgeRunning(QStringLiteral("http://127.0.0.1:18799/v1"), &bridgeErr, false) &&
              !bridgeErr.isEmpty(),
          "ensureWorkBuddyBridgeRunning returns readable error when autoStart=false and port is closed");

    // ---- 回复缓存 ----
    LlmClient::clearReplyCache();
    ChatReply cached;
    cached.ok = true;
    cached.replyText = QStringLiteral("缓存命中测试");
    cached.usedModel = QStringLiteral("gemini-2.5-flash");
    LlmClient::putReplyCache(cfg, "sys", hist, cached);

    ChatReply hit;
    check(LlmClient::peekReplyCache(cfg, "sys", hist, &hit) &&
              hit.replyText == cached.replyText,
          "cache hit on identical request");

    std::vector<ChatMessage> other{{"user", "上海三日游"}};
    ChatReply miss;
    check(!LlmClient::peekReplyCache(cfg, "sys", other, &miss),
          "cache miss when history differs");
    check(!LlmClient::peekReplyCache(cfg, "sys-other", hist, &miss),
          "cache miss when system prompt differs");

    // 失败结果绝不能进缓存，否则偶发错误会被永久钉死
    ChatReply bad;
    bad.ok = false;
    bad.errorMessage = QStringLiteral("HTTP 500");
    LlmClient::putReplyCache(cfg, "sys", other, bad);
    check(!LlmClient::peekReplyCache(cfg, "sys", other, &miss),
          "failed replies are never cached");

    LlmClient::clearReplyCache();
    check(LlmClient::replyCacheSize() == 0, "cache cleared");

    // 重试判定：限流/5xx 值得重试，鉴权失败不值得
    check(LlmClient::isRetryableStatus(429) && LlmClient::isRetryableStatus(503) &&
              LlmClient::isRetryableStatus(0),
          "retryable: 429 / 5xx / network");
    check(!LlmClient::isRetryableStatus(401) && !LlmClient::isRetryableStatus(400),
          "not retryable: 401 / 400");

    std::cout << "[PASS] streaming delta parsing, stream request building and reply cache\n";
}

static void testStandaloneAigcPhotoRequestAndExport() {
    const QString tmpDir = QStringLiteral("build/_tmp_aigc_test");
    QDir().mkpath(tmpDir);
    QStringList photoPaths;
    for (int i = 0; i < 4; ++i) {
        const QString p = tmpDir + QStringLiteral("/sample_photo_%1.png").arg(i);
        QImage sample(320, 180, QImage::Format_RGB32);
        sample.fill(QColor(40 + i * 35, 110 + i * 20, 198 - i * 18));
        assert(sample.save(p, "PNG"));
        photoPaths.append(p);
    }

    AigcVideoRequest req;
    req.location = "西湖";
    req.title = "测试短片";
    req.description = "清晨薄雾笼罩湖面。镜头缓缓掠过苏堤和古老石桥。";
    req.visualStyle = "电影胶片写实风";
    for (const QString& p : photoPaths) {
        req.photoPaths.push_back(p.toStdString());
    }

    LlmEndpointConfig cfg;
    cfg.provider = AigcProvider::PollinationsFreeAI;
    const AigcAnimationResult res = AigcAnimator::generateFromRequest(req, cfg);
    assert(res.frames.size() == 4);
    assert(res.frames[0].imagePath == photoPaths[0].toStdString());
    assert(res.frames[3].imagePath == photoPaths[3].toStdString());
    assert(!res.frames[0].narration.empty());
    assert(res.frames[0].narration.find("薄雾") != std::string::npos);

    const QString outAvi = tmpDir + QStringLiteral("/exported.avi");
    const std::string saved = AigcAnimator::exportAnimationToFile(res, req.location, req.visualStyle, outAvi.toStdString());
    assert(!saved.empty());
    QFileInfo fi(QString::fromStdString(saved));
    assert(fi.exists() && fi.size() > 10000);

    QDir(tmpDir).removeRecursively();
    std::cout << "[PASS] standalone AigcVideoRequest (4 photos + text -> video export)\n";
}

int main(int argc, char** argv) {
#ifndef Q_OS_WIN
    qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QGuiApplication app(argc, argv);
    testAllProviderPresetsAndUrls();
    testGeminiTextAndImageParsing();
    testAnthropicClaudeParsing();
    testOpenAiAndReasoningParsing();
    testSmartProviderDetection();
    testStreamDeltaAndCache();
    testStandaloneAigcPhotoRequestAndExport();
    if (gStreamFailures > 0) {
        std::cout << "STREAM/CACHE TESTS FAILED: " << gStreamFailures << "\n";
        return 1;
    }
    std::cout << "ALL 18-PROVIDER LLM PROTOCOL UNIT TESTS PASSED!\n";
    return 0;
}
