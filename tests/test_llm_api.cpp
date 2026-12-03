// tests/test_llm_api.cpp
// Google Gemini 原生 API 与 OpenAI 兼容对话/生图协议单元测试（离线确定性验证）
#include <QByteArray>
#include <QCoreApplication>
#include <QString>
#include <cassert>
#include <iostream>

#include "aigc/llm_client.h"

using namespace travel;
using namespace travel::aigc;

static void testUrlBuilders() {
    // 1. Google Gemini 原生 URL 构建与反代兼容
    assert(LlmClient::buildGeminiGenerateUrl("https://generativelanguage.googleapis.com", "gemini-2.5-flash") ==
           "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent");
    assert(LlmClient::buildGeminiGenerateUrl("https://my-proxy.example.com/v1beta/", "models/gemini-2.5-flash-image") ==
           "https://my-proxy.example.com/v1beta/models/gemini-2.5-flash-image:generateContent");
    assert(LlmClient::buildGeminiModelsUrl("https://generativelanguage.googleapis.com/") ==
           "https://generativelanguage.googleapis.com/v1beta/models");

    // 2. OpenAI 兼容 URL 构建（DeepSeek / DashScope / Zhipu / 通用中转站）
    assert(LlmClient::buildOpenAiChatUrl("https://api.deepseek.com/v1") ==
           "https://api.deepseek.com/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://dashscope.aliyuncs.com/compatible-mode/v1/") ==
           "https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://open.bigmodel.cn/api/paas/v4") ==
           "https://open.bigmodel.cn/api/paas/v4/chat/completions");
    assert(LlmClient::buildOpenAiChatUrl("https://relay.example.com") ==
           "https://relay.example.com/v1/chat/completions");
    assert(LlmClient::buildOpenAiModelsUrl("https://api.openai.com/v1") ==
           "https://api.openai.com/v1/models");
    std::cout << "[PASS] Gemini & OpenAI URL builders\n";
}

static void testGeminiTextAndErrorParsing() {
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

    const QByteArray blockedJson = R"({"candidates":[],"promptFeedback":{"blockReason":"SAFETY"}})";
    assert(!LlmClient::parseGeminiTextResponse(blockedJson, &text, &err));
    assert(err.contains("SAFETY"));
    std::cout << "[PASS] Gemini text & error JSON parser\n";
}

static void testGeminiImageInlineDataParsing() {
    // 构造长度 > 500 字节的伪造图像载荷做 Base64 往返解码校验
    QByteArray rawPayload(600, 'A');
    const QByteArray b64 = rawPayload.toBase64();
    QByteArray imgJson =
        "{\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":["
        "{\"text\":\"Here is your Forbidden City snow scene.\"},"
        "{\"inlineData\":{\"mimeType\":\"image/png\",\"data\":\"" +
        b64 + "\"}}]}}]}";

    QByteArray decoded;
    QString mime, err;
    assert(LlmClient::parseGeminiImageBase64(imgJson, &decoded, &mime, &err));
    assert(decoded == rawPayload);
    assert(mime == "image/png");
    std::cout << "[PASS] Gemini native IMAGE inlineData Base64 parser\n";
}

static void testOpenAiTextParsing() {
    const QByteArray okJson = R"({
        "choices": [{
            "index": 0,
            "message": {"role": "assistant", "content": "推荐从北宫门进入颐和园，不走回头路。"}
        }]
    })";
    QString text, err;
    assert(LlmClient::parseOpenAiTextResponse(okJson, &text, &err));
    assert(text.contains("颐和园"));

    const QByteArray errJson = R"({"error":{"message":"Incorrect API key provided"}})";
    assert(!LlmClient::parseOpenAiTextResponse(errJson, &text, &err));
    assert(err.contains("Incorrect API key"));
    std::cout << "[PASS] OpenAI chat JSON parser\n";
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    testUrlBuilders();
    testGeminiTextAndErrorParsing();
    testGeminiImageInlineDataParsing();
    testOpenAiTextParsing();
    std::cout << "ALL LLM PROTOCOL UNIT TESTS PASSED!\n";
    return 0;
}
