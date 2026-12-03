// tests/test_llm_api.cpp
// 全主流大模型接口协议单元测试（Google Gemini 原生 / Anthropic Claude 原生 / OpenAI 兼容 17 家厂商）
#include <QByteArray>
#include <QCoreApplication>
#include <QString>
#include <cassert>
#include <iostream>

#include "aigc/llm_client.h"

using namespace travel;
using namespace travel::aigc;

static void testAllProviderPresetsAndUrls() {
    const auto providers = LlmClient::allChatProviders();
    assert(providers.size() == 17);
    for (ChatProvider p : providers) {
        assert(!LlmClient::defaultBaseUrl(p).isEmpty());
        assert(!LlmClient::defaultModel(p).isEmpty());
        assert(!LlmClient::presetModels(p).isEmpty());
        assert(!LlmClient::providerDisplayName(p).isEmpty());
    }
    // 本地 Ollama 必须允许免 Key 直连，其余云厂商需要 Key
    assert(!LlmClient::providerRequiresApiKey(ChatProvider::OllamaLocal));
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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    testAllProviderPresetsAndUrls();
    testGeminiTextAndImageParsing();
    testAnthropicClaudeParsing();
    testOpenAiAndReasoningParsing();
    testSmartProviderDetection();
    std::cout << "ALL 17-PROVIDER LLM PROTOCOL UNIT TESTS PASSED!\n";
    return 0;
}
