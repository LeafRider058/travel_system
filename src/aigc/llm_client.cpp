#include "aigc/llm_client.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <cstdlib>

namespace travel::aigc {

namespace {

QString trimTrailingSlash(QString s) {
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('/'))) {
        s.chop(1);
    }
    return s;
}

QString extractApiErrorText(const QByteArray& body) {
    if (body.isEmpty()) return QString();
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(body, &perr);
    if (perr.error == QJsonParseError::NoError && doc.isObject()) {
        QJsonObject obj = doc.object();
        if (obj.contains("error")) {
            QJsonValue ev = obj["error"];
            if (ev.isObject()) {
                QJsonObject eo = ev.toObject();
                const QString msg = eo["message"].toString();
                const QString status = eo["status"].toString();
                if (!msg.isEmpty()) {
                    return status.isEmpty() ? msg : (status + QStringLiteral(": ") + msg);
                }
            } else if (ev.isString()) {
                return ev.toString();
            }
        }
        if (obj.contains("message") && obj["message"].isString()) {
            return obj["message"].toString();
        }
    }
    return QString::fromUtf8(body.left(280));
}

struct HttpResult {
    bool ok = false;
    int httpStatus = 0;
    int elapsedMs = 0;
    QByteArray body;
    QString errorText;
};

HttpResult runHttpSync(const QNetworkRequest& req, const QByteArray* postPayload, int timeoutMs) {
    HttpResult res;
    QNetworkAccessManager mgr;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QElapsedTimer sw;
    sw.start();

    QNetworkReply* reply = postPayload ? mgr.post(req, *postPayload) : mgr.get(req);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        res.errorText = QStringLiteral("请求超时（%1 秒），请检查网络连接或自定义代理/中转地址").arg(timeoutMs / 1000);
        reply->abort();
        loop.quit();
    });
    timer.start(timeoutMs);
    loop.exec();

    res.elapsedMs = static_cast<int>(sw.elapsed());
    res.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    res.body = reply->readAll();
    if (reply->error() == QNetworkReply::NoError && res.httpStatus >= 200 && res.httpStatus < 300) {
        res.ok = true;
    } else if (res.errorText.isEmpty()) {
        const QString apiMsg = extractApiErrorText(res.body);
        if (!apiMsg.isEmpty()) {
            res.errorText = QStringLiteral("HTTP %1 · %2").arg(res.httpStatus).arg(apiMsg);
        } else {
            res.errorText = QStringLiteral("HTTP %1 · %2").arg(res.httpStatus).arg(reply->errorString());
        }
    }
    reply->deleteLater();
    return res;
}

QString providerKeyName(ChatProvider p) {
    switch (p) {
        case ChatProvider::GoogleGemini: return QStringLiteral("gemini");
        case ChatProvider::DeepSeek: return QStringLiteral("deepseek");
        case ChatProvider::DashScopeQwen: return QStringLiteral("dashscope");
        case ChatProvider::ZhipuGlm: return QStringLiteral("zhipu");
        case ChatProvider::SiliconFlow: return QStringLiteral("siliconflow");
        case ChatProvider::OpenAICompatible: return QStringLiteral("openai");
    }
    return QStringLiteral("gemini");
}

ChatProvider parseProviderKey(const QString& raw) {
    const QString s = raw.trimmed().toLower();
    if (s.contains("gemini") || s.contains("google")) return ChatProvider::GoogleGemini;
    if (s.contains("deepseek")) return ChatProvider::DeepSeek;
    if (s.contains("dashscope") || s.contains("qwen") || s.contains("wanx")) return ChatProvider::DashScopeQwen;
    if (s.contains("zhipu") || s.contains("glm")) return ChatProvider::ZhipuGlm;
    if (s.contains("silicon")) return ChatProvider::SiliconFlow;
    return ChatProvider::OpenAICompatible;
}

}  // namespace

QString LlmClient::defaultBaseUrl(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini:
            return QStringLiteral("https://generativelanguage.googleapis.com");
        case ChatProvider::DeepSeek:
            return QStringLiteral("https://api.deepseek.com/v1");
        case ChatProvider::DashScopeQwen:
            return QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1");
        case ChatProvider::ZhipuGlm:
            return QStringLiteral("https://open.bigmodel.cn/api/paas/v4");
        case ChatProvider::SiliconFlow:
            return QStringLiteral("https://api.siliconflow.cn/v1");
        case ChatProvider::OpenAICompatible:
            return QStringLiteral("https://api.openai.com/v1");
    }
    return QStringLiteral("https://generativelanguage.googleapis.com");
}

QString LlmClient::defaultModel(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini: return QStringLiteral("gemini-2.5-flash");
        case ChatProvider::DeepSeek: return QStringLiteral("deepseek-chat");
        case ChatProvider::DashScopeQwen: return QStringLiteral("qwen-plus");
        case ChatProvider::ZhipuGlm: return QStringLiteral("glm-4-flash");
        case ChatProvider::SiliconFlow: return QStringLiteral("Qwen/Qwen2.5-7B-Instruct");
        case ChatProvider::OpenAICompatible: return QStringLiteral("gpt-4o-mini");
    }
    return QStringLiteral("gemini-2.5-flash");
}

QStringList LlmClient::presetModels(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini:
            return {QStringLiteral("gemini-2.5-flash"),
                    QStringLiteral("gemini-2.5-pro"),
                    QStringLiteral("gemini-3.5-flash-lite"),
                    QStringLiteral("gemini-3.1-flash-lite"),
                    QStringLiteral("gemini-2.0-flash")};
        case ChatProvider::DeepSeek:
            return {QStringLiteral("deepseek-chat"), QStringLiteral("deepseek-reasoner")};
        case ChatProvider::DashScopeQwen:
            return {QStringLiteral("qwen-plus"), QStringLiteral("qwen-turbo"), QStringLiteral("qwen-max")};
        case ChatProvider::ZhipuGlm:
            return {QStringLiteral("glm-4-flash"), QStringLiteral("glm-4-air"), QStringLiteral("glm-4-plus")};
        case ChatProvider::SiliconFlow:
            return {QStringLiteral("Qwen/Qwen2.5-7B-Instruct"),
                    QStringLiteral("deepseek-ai/DeepSeek-V3"),
                    QStringLiteral("Qwen/Qwen2.5-72B-Instruct")};
        case ChatProvider::OpenAICompatible:
            return {QStringLiteral("gpt-4o-mini"), QStringLiteral("gpt-4o"), QStringLiteral("gemini-2.5-flash")};
    }
    return {QStringLiteral("gemini-2.5-flash")};
}

QString LlmClient::providerDisplayName(ChatProvider provider) {
    switch (provider) {
        case ChatProvider::GoogleGemini: return QStringLiteral("Google Gemini (原生 API)");
        case ChatProvider::DeepSeek: return QStringLiteral("DeepSeek (OpenAI 兼容)");
        case ChatProvider::DashScopeQwen: return QStringLiteral("阿里云通义千问 (DashScope)");
        case ChatProvider::ZhipuGlm: return QStringLiteral("智谱清言 GLM (BigModel)");
        case ChatProvider::SiliconFlow: return QStringLiteral("硅基流动 SiliconFlow");
        case ChatProvider::OpenAICompatible: return QStringLiteral("OpenAI / 第三方中转站");
    }
    return QStringLiteral("Google Gemini");
}

ChatEndpointConfig LlmClient::loadSavedConfig() {
    ChatEndpointConfig cfg;
    cfg.provider = ChatProvider::GoogleGemini;
    cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
    cfg.modelName = defaultModel(cfg.provider).toStdString();
    cfg.imageModelName = "gemini-2.5-flash-image";

    // 1. 优先从环境变量读取（严禁硬编码密钥）
    auto getEnvStr = [](const char* name) -> std::string {
        const char* v = std::getenv(name);
        return (v && v[0] != '\0') ? std::string(v) : std::string();
    };

    if (const std::string gk = getEnvStr("GEMINI_API_KEY"); !gk.empty()) {
        cfg.provider = ChatProvider::GoogleGemini;
        cfg.apiKey = gk;
        if (const std::string gb = getEnvStr("GEMINI_BASE_URL"); !gb.empty()) cfg.apiBaseUrl = gb;
    } else if (const std::string g2 = getEnvStr("GOOGLE_API_KEY"); !g2.empty()) {
        cfg.provider = ChatProvider::GoogleGemini;
        cfg.apiKey = g2;
    } else if (const std::string dk = getEnvStr("DEEPSEEK_API_KEY"); !dk.empty()) {
        cfg.provider = ChatProvider::DeepSeek;
        cfg.apiKey = dk;
        cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
        cfg.modelName = defaultModel(cfg.provider).toStdString();
    } else if (const std::string qk = getEnvStr("DASHSCOPE_API_KEY"); !qk.empty()) {
        cfg.provider = ChatProvider::DashScopeQwen;
        cfg.apiKey = qk;
        cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
        cfg.modelName = defaultModel(cfg.provider).toStdString();
    } else if (const std::string zk = getEnvStr("ZHIPU_API_KEY"); !zk.empty()) {
        cfg.provider = ChatProvider::ZhipuGlm;
        cfg.apiKey = zk;
        cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
        cfg.modelName = defaultModel(cfg.provider).toStdString();
    } else if (const std::string sk = getEnvStr("SILICONFLOW_API_KEY"); !sk.empty()) {
        cfg.provider = ChatProvider::SiliconFlow;
        cfg.apiKey = sk;
        cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
        cfg.modelName = defaultModel(cfg.provider).toStdString();
    } else if (const std::string ok = getEnvStr("OPENAI_API_KEY"); !ok.empty()) {
        cfg.provider = ChatProvider::OpenAICompatible;
        cfg.apiKey = ok;
        cfg.apiBaseUrl = getEnvStr("OPENAI_BASE_URL").empty()
                             ? defaultBaseUrl(cfg.provider).toStdString()
                             : getEnvStr("OPENAI_BASE_URL");
        cfg.modelName = defaultModel(cfg.provider).toStdString();
    }

    // 2. 读取本地被 .gitignore 忽略的 config/secrets.json（若存在则覆盖）
    QFile f(QStringLiteral("config/secrets.json"));
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        if (obj.contains("chat_provider") || obj.contains("provider")) {
            const QString ps = obj.contains("chat_provider") ? obj["chat_provider"].toString()
                                                             : obj["provider"].toString();
            cfg.provider = parseProviderKey(ps);
            cfg.apiBaseUrl = defaultBaseUrl(cfg.provider).toStdString();
            cfg.modelName = defaultModel(cfg.provider).toStdString();
        }
        if (obj.contains("api_key") && !obj["api_key"].toString().isEmpty()) {
            cfg.apiKey = obj["api_key"].toString().toStdString();
        }
        if (obj.contains("api_base_url") && !obj["api_base_url"].toString().isEmpty()) {
            cfg.apiBaseUrl = obj["api_base_url"].toString().toStdString();
        }
        if (obj.contains("chat_model") && !obj["chat_model"].toString().isEmpty()) {
            cfg.modelName = obj["chat_model"].toString().toStdString();
        } else if (obj.contains("model") && !obj["model"].toString().isEmpty()) {
            cfg.modelName = obj["model"].toString().toStdString();
        }
        if (obj.contains("image_model") && !obj["image_model"].toString().isEmpty()) {
            cfg.imageModelName = obj["image_model"].toString().toStdString();
        }
    }
    return cfg;
}

bool LlmClient::saveConfigToLocal(const ChatEndpointConfig& cfg) {
    QDir().mkpath(QStringLiteral("config"));
    QJsonObject obj;
    QFile existing(QStringLiteral("config/secrets.json"));
    if (existing.open(QIODevice::ReadOnly)) {
        obj = QJsonDocument::fromJson(existing.readAll()).object();
        existing.close();
    }
    obj["provider"] = providerKeyName(cfg.provider);
    obj["chat_provider"] = providerKeyName(cfg.provider);
    obj["api_key"] = QString::fromStdString(cfg.apiKey);
    obj["api_base_url"] = QString::fromStdString(cfg.apiBaseUrl);
    obj["chat_model"] = QString::fromStdString(cfg.modelName);
    obj["model"] = QString::fromStdString(cfg.modelName);
    if (!cfg.imageModelName.empty()) {
        obj["image_model"] = QString::fromStdString(cfg.imageModelName);
    }
    QFile out(QStringLiteral("config/secrets.json"));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    out.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    out.close();
    return true;
}

QString LlmClient::buildGeminiGenerateUrl(const QString& baseUrl, const QString& model) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::GoogleGemini);
    QString m = model.trimmed();
    if (m.startsWith(QStringLiteral("models/"))) {
        m = m.mid(7);
    }
    if (m.isEmpty()) m = defaultModel(ChatProvider::GoogleGemini);

    if (base.contains(QStringLiteral(":generateContent"))) {
        return base;
    }
    if (base.endsWith(QStringLiteral("/v1beta")) || base.endsWith(QStringLiteral("/v1"))) {
        return QStringLiteral("%1/models/%2:generateContent").arg(base, m);
    }
    return QStringLiteral("%1/v1beta/models/%2:generateContent").arg(base, m);
}

QString LlmClient::buildGeminiModelsUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::GoogleGemini);
    if (base.endsWith(QStringLiteral("/v1beta")) || base.endsWith(QStringLiteral("/v1"))) {
        return base + QStringLiteral("/models");
    }
    return base + QStringLiteral("/v1beta/models");
}

QString LlmClient::buildOpenAiChatUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::OpenAICompatible);
    if (base.endsWith(QStringLiteral("/chat/completions"))) {
        return base;
    }
    if (base.endsWith(QStringLiteral("/v1")) || base.endsWith(QStringLiteral("/v4")) ||
        base.endsWith(QStringLiteral("/compatible-mode/v1"))) {
        return base + QStringLiteral("/chat/completions");
    }
    return base + QStringLiteral("/v1/chat/completions");
}

QString LlmClient::buildOpenAiModelsUrl(const QString& baseUrl) {
    QString base = trimTrailingSlash(baseUrl);
    if (base.isEmpty()) base = defaultBaseUrl(ChatProvider::OpenAICompatible);
    if (base.endsWith(QStringLiteral("/chat/completions"))) {
        base.chop(QStringLiteral("/chat/completions").size());
        return base + QStringLiteral("/models");
    }
    if (base.endsWith(QStringLiteral("/v1")) || base.endsWith(QStringLiteral("/v4")) ||
        base.endsWith(QStringLiteral("/compatible-mode/v1"))) {
        return base + QStringLiteral("/models");
    }
    return base + QStringLiteral("/v1/models");
}

bool LlmClient::parseGeminiTextResponse(const QByteArray& jsonBytes, QString* textOut, QString* errOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("Gemini 返回非标准 JSON：%1").arg(QString::fromUtf8(jsonBytes.left(200)));
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray cands = root["candidates"].toArray();
    if (cands.isEmpty()) {
        const QString blockReason = root["promptFeedback"].toObject()["blockReason"].toString();
        if (errOut) {
            *errOut = blockReason.isEmpty()
                          ? QStringLiteral("Gemini 返回空候选列表")
                          : QStringLiteral("请求被安全策略拦截：%1").arg(blockReason);
        }
        return false;
    }
    QJsonArray parts = cands.first().toObject()["content"].toObject()["parts"].toArray();
    QStringList chunks;
    for (const QJsonValue& pv : parts) {
        const QString t = pv.toObject()["text"].toString();
        if (!t.isEmpty()) chunks.append(t);
    }
    if (chunks.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("Gemini 响应中未包含文本内容");
        return false;
    }
    if (textOut) *textOut = chunks.join(QStringLiteral("\n")).trimmed();
    return true;
}

bool LlmClient::parseGeminiImageBase64(const QByteArray& jsonBytes,
                                       QByteArray* imgBytesOut,
                                       QString* mimeOut,
                                       QString* errOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("Gemini 图像接口返回非标准 JSON");
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray cands = root["candidates"].toArray();
    for (const QJsonValue& cv : cands) {
        QJsonArray parts = cv.toObject()["content"].toObject()["parts"].toArray();
        for (const QJsonValue& pv : parts) {
            QJsonObject po = pv.toObject();
            QJsonObject inlineObj = po.contains("inlineData") ? po["inlineData"].toObject()
                                                              : po["inline_data"].toObject();
            if (inlineObj.contains("data") && !inlineObj["data"].toString().isEmpty()) {
                QByteArray decoded = QByteArray::fromBase64(inlineObj["data"].toString().toLatin1());
                if (decoded.size() > 500) {
                    if (imgBytesOut) *imgBytesOut = decoded;
                    if (mimeOut) {
                        *mimeOut = inlineObj.contains("mimeType") ? inlineObj["mimeType"].toString()
                                                                  : inlineObj["mime_type"].toString();
                    }
                    return true;
                }
            }
        }
    }
    if (errOut) {
        QString fallbackTxt;
        if (parseGeminiTextResponse(jsonBytes, &fallbackTxt, nullptr) && !fallbackTxt.isEmpty()) {
            *errOut = QStringLiteral("模型返回文本而非图像（请确认模型支持 IMAGE 模态）：%1").arg(fallbackTxt.left(120));
        } else {
            *errOut = QStringLiteral("Gemini 响应中未找到 inlineData 图像数据");
        }
    }
    return false;
}

bool LlmClient::parseOpenAiTextResponse(const QByteArray& jsonBytes, QString* textOut, QString* errOut) {
    QJsonParseError perr{};
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errOut) *errOut = QStringLiteral("接口返回非标准 JSON：%1").arg(QString::fromUtf8(jsonBytes.left(200)));
        return false;
    }
    QJsonObject root = doc.object();
    if (root.contains("error")) {
        if (errOut) *errOut = extractApiErrorText(jsonBytes);
        return false;
    }
    QJsonArray choices = root["choices"].toArray();
    if (choices.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("响应中缺少 choices 字段");
        return false;
    }
    QJsonObject msg = choices.first().toObject()["message"].toObject();
    QString text = msg["content"].toString().trimmed();
    if (text.isEmpty()) {
        text = choices.first().toObject()["text"].toString().trimmed();
    }
    if (text.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("模型返回内容为空");
        return false;
    }
    if (textOut) *textOut = text;
    return true;
}

ChatReply LlmClient::chat(const ChatEndpointConfig& cfg,
                          const QString& systemPrompt,
                          const std::vector<ChatMessage>& history) {
    ChatReply out;
    const QString apiKey = QString::fromStdString(cfg.apiKey).trimmed();
    const QString model = cfg.modelName.empty() ? defaultModel(cfg.provider)
                                                : QString::fromStdString(cfg.modelName).trimmed();
    const QString baseUrl = cfg.apiBaseUrl.empty() ? defaultBaseUrl(cfg.provider)
                                                   : QString::fromStdString(cfg.apiBaseUrl).trimmed();
    out.usedModel = model;

    if (apiKey.isEmpty()) {
        out.errorMessage = QStringLiteral("未配置 API Key");
        return out;
    }

    if (cfg.provider == ChatProvider::GoogleGemini) {
        const QString url = buildGeminiGenerateUrl(baseUrl, model);
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());

        QJsonObject body;
        if (!systemPrompt.trimmed().isEmpty()) {
            QJsonObject sysPart;
            sysPart["text"] = systemPrompt;
            QJsonObject sysObj;
            sysObj["parts"] = QJsonArray{sysPart};
            body["systemInstruction"] = sysObj;
        }
        QJsonArray contents;
        for (const auto& m : history) {
            QJsonObject part;
            part["text"] = QString::fromStdString(m.content);
            QJsonObject turn;
            turn["role"] = (m.role == "assistant" || m.role == "model") ? QStringLiteral("model")
                                                                        : QStringLiteral("user");
            turn["parts"] = QJsonArray{part};
            contents.append(turn);
        }
        body["contents"] = contents;

        QJsonObject genCfg;
        genCfg["temperature"] = cfg.temperature;
        body["generationConfig"] = genCfg;

        QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
        HttpResult hr = runHttpSync(req, &payload, 35000);
        out.httpStatus = hr.httpStatus;
        out.elapsedMs = hr.elapsedMs;
        if (!hr.ok) {
            out.errorMessage = hr.errorText;
            return out;
        }
        out.ok = parseGeminiTextResponse(hr.body, &out.replyText, &out.errorMessage);
        return out;
    }

    // OpenAI 兼容协议（DeepSeek / 通义千问 / 智谱 GLM / 硅基流动 / OpenAI / 任意中转站）
    const QString url = buildOpenAiChatUrl(baseUrl);
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());

    QJsonArray msgs;
    if (!systemPrompt.trimmed().isEmpty()) {
        QJsonObject sys;
        sys["role"] = "system";
        sys["content"] = systemPrompt;
        msgs.append(sys);
    }
    for (const auto& m : history) {
        QJsonObject turn;
        turn["role"] = (m.role == "assistant" || m.role == "model") ? QStringLiteral("assistant")
                                                                    : QStringLiteral("user");
        turn["content"] = QString::fromStdString(m.content);
        msgs.append(turn);
    }

    QJsonObject body;
    body["model"] = model;
    body["messages"] = msgs;
    body["temperature"] = cfg.temperature;

    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    HttpResult hr = runHttpSync(req, &payload, 35000);
    out.httpStatus = hr.httpStatus;
    out.elapsedMs = hr.elapsedMs;
    if (!hr.ok) {
        out.errorMessage = hr.errorText;
        return out;
    }
    out.ok = parseOpenAiTextResponse(hr.body, &out.replyText, &out.errorMessage);
    return out;
}

ModelListResult LlmClient::testConnectionAndListModels(const ChatEndpointConfig& cfg) {
    ModelListResult out;
    const QString apiKey = QString::fromStdString(cfg.apiKey).trimmed();
    const QString baseUrl = cfg.apiBaseUrl.empty() ? defaultBaseUrl(cfg.provider)
                                                   : QString::fromStdString(cfg.apiBaseUrl).trimmed();
    if (apiKey.isEmpty()) {
        out.message = QStringLiteral("请先输入 API Key 再测试连接");
        return out;
    }

    if (cfg.provider == ChatProvider::GoogleGemini) {
        const QString url = buildGeminiModelsUrl(baseUrl);
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("x-goog-api-key", apiKey.toUtf8());
        HttpResult hr = runHttpSync(req, nullptr, 15000);
        out.httpStatus = hr.httpStatus;
        out.elapsedMs = hr.elapsedMs;
        if (!hr.ok) {
            out.message = hr.errorText;
            return out;
        }
        QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["models"].toArray();
        for (const QJsonValue& mv : arr) {
            QJsonObject mo = mv.toObject();
            QString name = mo["name"].toString();
            if (name.startsWith(QStringLiteral("models/"))) name = name.mid(7);
            if (name.contains(QStringLiteral("gemini"), Qt::CaseInsensitive)) {
                out.models.append(name);
            }
        }
        out.models.removeDuplicates();
        out.ok = true;
        out.message = QStringLiteral("Gemini API 连接成功（%1 ms），已拉取 %2 个可用 Gemini 模型")
                          .arg(hr.elapsedMs)
                          .arg(out.models.size());
        return out;
    }

    const QString url = buildOpenAiModelsUrl(baseUrl);
    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.toUtf8());
    HttpResult hr = runHttpSync(req, nullptr, 15000);
    out.httpStatus = hr.httpStatus;
    out.elapsedMs = hr.elapsedMs;
    if (!hr.ok) {
        out.message = hr.errorText;
        return out;
    }
    QJsonArray arr = QJsonDocument::fromJson(hr.body).object()["data"].toArray();
    for (const QJsonValue& mv : arr) {
        const QString id = mv.toObject()["id"].toString().trimmed();
        if (!id.isEmpty()) out.models.append(id);
    }
    out.models.removeDuplicates();
    out.ok = true;
    out.message = QStringLiteral("接口连接成功（%1 ms），已拉取 %2 个可用模型")
                      .arg(hr.elapsedMs)
                      .arg(out.models.size());
    return out;
}

bool LlmClient::generateGeminiImage(const QString& baseUrl,
                                    const QString& model,
                                    const QString& apiKey,
                                    const QString& prompt,
                                    const QString& aspectRatio,
                                    const QString& savePath,
                                    QString* errOut) {
    const QString key = apiKey.trimmed();
    if (key.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("未提供 Gemini API Key");
        return false;
    }
    const QString m = model.trimmed().isEmpty() ? QStringLiteral("gemini-2.5-flash-image") : model.trimmed();
    const QString url = buildGeminiGenerateUrl(baseUrl, m);

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("x-goog-api-key", key.toUtf8());

    QJsonObject textPart;
    textPart["text"] = prompt;
    QJsonObject userTurn;
    userTurn["role"] = "user";
    userTurn["parts"] = QJsonArray{textPart};

    QJsonObject imageCfg;
    imageCfg["aspectRatio"] = aspectRatio.isEmpty() ? QStringLiteral("16:9") : aspectRatio;

    QJsonObject genCfg;
    genCfg["responseModalities"] = QJsonArray{"TEXT", "IMAGE"};
    genCfg["imageConfig"] = imageCfg;

    QJsonObject body;
    body["contents"] = QJsonArray{userTurn};
    body["generationConfig"] = genCfg;

    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    HttpResult hr = runHttpSync(req, &payload, 45000);
    if (!hr.ok) {
        if (errOut) *errOut = hr.errorText;
        return false;
    }

    QByteArray imgBytes;
    QString mime;
    if (!parseGeminiImageBase64(hr.body, &imgBytes, &mime, errOut)) {
        return false;
    }

    QImage img;
    if (!img.loadFromData(imgBytes) || img.isNull()) {
        if (errOut) *errOut = QStringLiteral("Gemini 返回的图像字节解码失败");
        return false;
    }
    QImage scaled = img.scaled(960, 540, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (scaled.width() > 960 || scaled.height() > 540) {
        scaled = scaled.copy((scaled.width() - 960) / 2, (scaled.height() - 540) / 2, 960, 540);
    }
    return scaled.save(savePath, "JPG", 92);
}

}  // namespace travel::aigc
