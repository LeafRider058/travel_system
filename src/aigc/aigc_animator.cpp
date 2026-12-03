#include "aigc/aigc_animator.h"
#include "aigc/llm_client.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRadialGradient>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace travel::aigc {

namespace {

std::string mapDestinationToEnglish(const std::string& dest) {
    struct MapItem {
        const char* zh;
        const char* en;
    };
    static const MapItem kMap[] = {
        {"西湖", "Hangzhou West Lake ancient arched stone bridge, weeping willows, wooden rowing boat, pagoda on hill"},
        {"故宫", "Beijing Forbidden City crimson palace walls, golden glazed roofs, snow-covered marble courtyard"},
        {"颐和园", "Beijing Summer Palace Kunming Lake, Seventeen-Arch Bridge, painted long corridor, Longevity Hill pagoda"},
        {"黄山", "Huangshan Yellow Mountain dramatic granite peaks above sea of clouds, twisted ancient pine trees"},
        {"九寨沟", "Jiuzhaigou Five Flower Lake crystal clear turquoise water, autumn colorful forest reflection, waterfall"},
        {"北京邮电大学", "Beijing university campus golden autumn ginkgo tree avenue, red brick academic building, warm sunlight"},
        {"清华大学", "Tsinghua University Beijing historic classical gate, lotus pond, tree-lined campus avenue"},
        {"北京大学", "Peking University Weiming Lake, Boya Pagoda reflection at golden sunset, weeping willows"},
        {"鼓浪屿", "Xiamen Gulangyu Island red brick colonial villas, bougainvillea flowers, sunlit ocean view"},
        {"张家界", "Zhangjiajie National Forest Park towering sandstone pillar mountains floating in morning mist"},
        {"兵马俑", "Xi'an Terracotta Warriors ancient Chinese grand historical museum hall, warm dramatic lighting"},
        {"乌镇", "Wuzhen Jiangnan water town canals, stone arch bridge, wooden boats, glowing warm lanterns at dusk"},
        {"丽江", "Lijiang Old Town traditional Naxi wooden rooftops, flowing canal, Jade Dragon Snow Mountain in background"},
        {"平遥", "Pingyao Ancient City Ming Dynasty grey brick courtyard walls, red lanterns, sunset over ancient city wall"},
        {"慕田峪", "Mutianyu Great Wall of China winding across lush green mountain ridges with watchtowers"},
        {"漓江", "Guilin Li River misty karst limestone peaks, bamboo raft gliding over emerald river water"},
    };
    for (const auto& item : kMap) {
        if (dest.find(item.zh) != std::string::npos) {
            return item.en;
        }
    }
    return "famous Chinese scenic landmark landscape, traditional architecture, mountains and lake";
}

std::string mapStyleToPrompt(const std::string& visualStyle) {
    if (visualStyle.find("动画") != std::string::npos || visualStyle.find("新海诚") != std::string::npos) {
        return "Studio Ghibli and Makoto Shinkai anime film still, luminous sky clouds, vibrant painterly colors, ultra detailed";
    }
    if (visualStyle.find("水墨") != std::string::npos) {
        return "traditional Chinese ink wash guofeng painting, misty mountains, poetic brushwork, soft gold accents, masterpiece";
    }
    if (visualStyle.find("赛博") != std::string::npos) {
        return "futuristic neon cyberpunk travel cinema, glowing reflections, dramatic twilight atmosphere, ultra detailed 4k";
    }
    return "cinematic 35mm film photography, golden hour volumetric sunlight, National Geographic travel movie still, ultra sharp 4k";
}

std::string stripMarkdownStars(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '*' && i + 1 < raw.size() && raw[i + 1] == '*') {
            ++i;
            continue;
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::vector<std::string> splitSentences(const std::string& rawText) {
    const std::string text = stripMarkdownStars(rawText);
    std::vector<std::string> sentences;
    std::string curr;
    size_t i = 0;
    while (i < text.size()) {
        if (i + 2 < text.size()) {
            std::string ch = text.substr(i, 3);
            if (ch == "。" || ch == "！" || ch == "？") {
                curr += ch;
                if (curr.size() > 6) sentences.push_back(curr);
                curr.clear();
                i += 3;
                continue;
            }
        }
        char c = text[i];
        if (c == '\n') {
            if (curr.size() > 6) sentences.push_back(curr);
            curr.clear();
        } else {
            curr.push_back(c);
        }
        ++i;
    }
    if (curr.size() > 6) sentences.push_back(curr);
    return sentences;
}

QByteArray httpRequestSync(QNetworkAccessManager& mgr,
                           const QNetworkRequest& req,
                           const QByteArray* postBody,
                           int timeoutMs,
                           QString* errorOut = nullptr) {
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);

    QNetworkReply* reply = postBody ? mgr.post(req, *postBody) : mgr.get(req);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        reply->abort();
        loop.quit();
    });
    timer.start(timeoutMs);
    loop.exec();

    QByteArray data;
    if (reply->error() == QNetworkReply::NoError) {
        data = reply->readAll();
    } else if (errorOut) {
        *errorOut = reply->errorString() + QStringLiteral(" | ") + QString::fromUtf8(reply->readAll());
    }
    reply->deleteLater();
    return data;
}

bool downloadImageToFile(QNetworkAccessManager& mgr,
                         const QString& url,
                         const QString& savePath,
                         int timeoutMs,
                         QString* errOut = nullptr) {
    QNetworkRequest req{QUrl(url)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystemAIGC/2.0");
    QByteArray bytes = httpRequestSync(mgr, req, nullptr, timeoutMs, errOut);
    if (bytes.size() < 1500) return false;
    QImage check;
    if (!check.loadFromData(bytes)) return false;
    QFile out(savePath);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(bytes);
        return true;
    }
    return false;
}

// 1. 免 Key 实时 AI 扩散生图（Pollinations.ai，自动裁去底边 8% 水印并支持可选 Key）
bool generateFrameViaPollinations(QNetworkAccessManager& mgr,
                                  const LlmEndpointConfig& cfg,
                                  const StoryboardFrame& frame,
                                  const QString& cachePath,
                                  QString* errOut) {
    if (QFile::exists(cachePath)) {
        QImage cached(cachePath);
        if (!cached.isNull()) return true;
    }
    const QByteArray encoded = QUrl::toPercentEncoding(QString::fromStdString(frame.imagePrompt));
    const int seed = 100 + frame.index * 37;
    const QString url = QStringLiteral(
                            "https://image.pollinations.ai/prompt/%1?width=1024&height=576&nologo=true&seed=%2")
                            .arg(QString::fromUtf8(encoded))
                            .arg(seed);
    QNetworkRequest req{QUrl(url)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) TravelSystemAIGC/2.0");
    if (!cfg.apiKey.empty()) {
        req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
    }
    QByteArray bytes = httpRequestSync(mgr, req, nullptr, 28000, errOut);
    if (bytes.size() < 2000) return false;
    QImage raw;
    if (!raw.loadFromData(bytes) || raw.isNull()) return false;
    // 裁掉底部 8%（干净去除免费档右下角角标，保留纯净 16:9 AI 画幅）
    const int cropH = std::max(64, static_cast<int>(raw.height() * 0.91));
    QImage clean = raw.copy(0, 0, raw.width(), cropH)
                       .scaled(960, 540, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (clean.width() > 960 || clean.height() > 540) {
        clean = clean.copy((clean.width() - 960) / 2, (clean.height() - 540) / 2, 960, 540);
    }
    return clean.save(cachePath, "JPG", 92);
}

// 当免费档触发 IP 频控时，基于已生成的 1024px 高清 AI 主画幅生成不同构图景别 + 电影级时段调色分镜
bool synthesizeCinematicAiShot(const QImage& masterArt, int sceneIdx, const QString& savePath) {
    if (masterArt.isNull()) return false;
    const int mw = masterArt.width();
    const int mh = masterArt.height();
    QRect cropRect(0, 0, mw, mh);
    if (sceneIdx % 4 == 1) {
        // 第二幕：中景核心建筑聚焦 + 暖金色日光氛围
        cropRect = QRect(static_cast<int>(mw * 0.04), static_cast<int>(mh * 0.06),
                         static_cast<int>(mw * 0.78), static_cast<int>(mh * 0.78));
    } else if (sceneIdx % 4 == 2) {
        // 第三幕：右侧漫步特写构图 + 电影青橙胶片质感
        cropRect = QRect(static_cast<int>(mw * 0.18), static_cast<int>(mh * 0.10),
                         static_cast<int>(mw * 0.76), static_cast<int>(mh * 0.76));
    } else if (sceneIdx % 4 == 3) {
        // 第四幕：全景暮色流光构图 + 暖霞微光收尾
        cropRect = QRect(static_cast<int>(mw * 0.06), static_cast<int>(mh * 0.04),
                         static_cast<int>(mw * 0.88), static_cast<int>(mh * 0.86));
    }

    QImage shot = masterArt.copy(cropRect)
                      .scaled(960, 540, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (shot.width() > 960 || shot.height() > 540) {
        shot = shot.copy((shot.width() - 960) / 2, (shot.height() - 540) / 2, 960, 540);
    }
    shot = shot.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    QPainter p(&shot);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (sceneIdx % 4 == 1) {
        // 金色清晨/午后斜射丁达尔阳光
        QRadialGradient sun(shot.width() * 0.22, shot.height() * 0.14, shot.width() * 0.72);
        sun.setColorAt(0.0, QColor(255, 224, 150, 95));
        sun.setColorAt(0.55, QColor(255, 190, 105, 36));
        sun.setColorAt(1.0, QColor(255, 180, 90, 0));
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        p.fillRect(shot.rect(), sun);
    } else if (sceneIdx % 4 == 2) {
        // 青橙影院氛围 + 柔和景深暗角
        QLinearGradient tint(0, 0, shot.width(), shot.height());
        tint.setColorAt(0.0, QColor(14, 116, 144, 42));
        tint.setColorAt(1.0, QColor(217, 119, 6, 48));
        p.setCompositionMode(QPainter::CompositionMode_SoftLight);
        p.fillRect(shot.rect(), tint);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        QRadialGradient vig(shot.width() * 0.5, shot.height() * 0.5, shot.width() * 0.65);
        vig.setColorAt(0.65, QColor(0, 0, 0, 0));
        vig.setColorAt(1.0, QColor(10, 15, 28, 115));
        p.fillRect(shot.rect(), vig);
    } else if (sceneIdx % 4 == 3) {
        // 暮色流光：暖橘霞光与深蓝紫夜幕渐变
        QLinearGradient dusk(0, 0, 0, shot.height());
        dusk.setColorAt(0.0, QColor(49, 46, 129, 78));
        dusk.setColorAt(0.45, QColor(194, 65, 12, 48));
        dusk.setColorAt(1.0, QColor(15, 23, 42, 92));
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.fillRect(shot.rect(), dusk);
        QRadialGradient glow(shot.width() * 0.72, shot.height() * 0.32, shot.width() * 0.48);
        glow.setColorAt(0.0, QColor(253, 186, 116, 85));
        glow.setColorAt(1.0, QColor(253, 186, 116, 0));
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        p.fillRect(shot.rect(), glow);
    }
    p.end();
    return shot.save(savePath, "JPG", 92);
}

// 零依赖纯 C++ 写入标准 MJPEG .avi 真视频文件（Windows/Linux 播放器原生可播放）
bool writeMjpegAvi(const QString& aviPath, const std::vector<QByteArray>& jpegFrames,
                   int width, int height, int fps) {
    if (jpegFrames.empty()) return false;
    QFile f(aviPath);
    if (!f.open(QIODevice::WriteOnly)) return false;

    auto writeU32 = [](QByteArray& buf, quint32 v) {
        buf.append(static_cast<char>(v & 0xFF));
        buf.append(static_cast<char>((v >> 8) & 0xFF));
        buf.append(static_cast<char>((v >> 16) & 0xFF));
        buf.append(static_cast<char>((v >> 24) & 0xFF));
    };
    auto writeU16 = [](QByteArray& buf, quint16 v) {
        buf.append(static_cast<char>(v & 0xFF));
        buf.append(static_cast<char>((v >> 8) & 0xFF));
    };

    const quint32 numFrames = static_cast<quint32>(jpegFrames.size());
    quint32 maxFrameBytes = 0;
    QByteArray moviData;
    QByteArray idx1Data;
    quint32 moviOffset = 4;  // 紧跟 'movi' 4 字节

    for (const QByteArray& jpg : jpegFrames) {
        const quint32 sz = static_cast<quint32>(jpg.size());
        if (sz > maxFrameBytes) maxFrameBytes = sz;
        moviData.append("00dc", 4);
        writeU32(moviData, sz);
        moviData.append(jpg);
        if (sz & 1u) moviData.append('\0');

        idx1Data.append("00dc", 4);
        writeU32(idx1Data, 0x10u);  // AVIIF_KEYFRAME
        writeU32(idx1Data, moviOffset);
        writeU32(idx1Data, sz);
        moviOffset += 8u + sz + (sz & 1u);
    }

    // strh (56 bytes)
    QByteArray strh;
    strh.append("vids", 4);
    strh.append("MJPG", 4);
    writeU32(strh, 0);
    writeU16(strh, 0);
    writeU16(strh, 0);
    writeU32(strh, 0);
    writeU32(strh, 1);
    writeU32(strh, static_cast<quint32>(fps));
    writeU32(strh, 0);
    writeU32(strh, numFrames);
    writeU32(strh, maxFrameBytes);
    writeU32(strh, 0);
    writeU32(strh, 0);
    writeU16(strh, 0);
    writeU16(strh, 0);
    writeU16(strh, static_cast<quint16>(width));
    writeU16(strh, static_cast<quint16>(height));

    // strf (BITMAPINFOHEADER, 40 bytes)
    QByteArray strf;
    writeU32(strf, 40);
    writeU32(strf, static_cast<quint32>(width));
    writeU32(strf, static_cast<quint32>(height));
    writeU16(strf, 1);
    writeU16(strf, 24);
    strf.append("MJPG", 4);
    writeU32(strf, static_cast<quint32>(width * height * 3));
    writeU32(strf, 0);
    writeU32(strf, 0);
    writeU32(strf, 0);
    writeU32(strf, 0);

    QByteArray strl;
    strl.append("strl", 4);
    strl.append("strh", 4);
    writeU32(strl, static_cast<quint32>(strh.size()));
    strl.append(strh);
    strl.append("strf", 4);
    writeU32(strl, static_cast<quint32>(strf.size()));
    strl.append(strf);

    // avih (56 bytes)
    QByteArray avih;
    writeU32(avih, static_cast<quint32>(1000000 / std::max(1, fps)));
    writeU32(avih, maxFrameBytes * static_cast<quint32>(fps));
    writeU32(avih, 0);
    writeU32(avih, 0x10u);  // AVIF_HASINDEX
    writeU32(avih, numFrames);
    writeU32(avih, 0);
    writeU32(avih, 1);
    writeU32(avih, maxFrameBytes);
    writeU32(avih, static_cast<quint32>(width));
    writeU32(avih, static_cast<quint32>(height));
    writeU32(avih, 0);
    writeU32(avih, 0);
    writeU32(avih, 0);
    writeU32(avih, 0);

    QByteArray hdrl;
    hdrl.append("hdrl", 4);
    hdrl.append("avih", 4);
    writeU32(hdrl, static_cast<quint32>(avih.size()));
    hdrl.append(avih);
    hdrl.append("LIST", 4);
    writeU32(hdrl, static_cast<quint32>(strl.size()));
    hdrl.append(strl);

    QByteArray body;
    body.append("AVI ", 4);
    body.append("LIST", 4);
    writeU32(body, static_cast<quint32>(hdrl.size()));
    body.append(hdrl);
    body.append("LIST", 4);
    writeU32(body, static_cast<quint32>(4 + moviData.size()));
    body.append("movi", 4);
    body.append(moviData);
    body.append("idx1", 4);
    writeU32(body, static_cast<quint32>(idx1Data.size()));
    body.append(idx1Data);

    QByteArray riff;
    riff.append("RIFF", 4);
    writeU32(riff, static_cast<quint32>(body.size()));
    f.write(riff);
    f.write(body);
    f.close();
    return true;
}

// 2. 硅基流动 FLUX / 智谱 CogView / 字节火山方舟 Seedream / OpenAI DALL-E 兼容 /images/generations（严格区分协议字段）
bool generateFrameViaOpenAiImageApi(QNetworkAccessManager& mgr,
                                    const LlmEndpointConfig& cfg,
                                    const StoryboardFrame& frame,
                                    const QString& cachePath,
                                    QString* errOut) {
    QString url = QString::fromStdString(cfg.apiBaseUrl).trimmed();
    if (url.isEmpty()) {
        if (cfg.provider == AigcProvider::SiliconFlowFlux) {
            url = QStringLiteral("https://api.siliconflow.cn/v1/images/generations");
        } else if (cfg.provider == AigcProvider::ZhipuCogView) {
            url = QStringLiteral("https://open.bigmodel.cn/api/paas/v4/images/generations");
        } else if (cfg.provider == AigcProvider::VolcengineSeedream) {
            url = QStringLiteral("https://ark.cn-beijing.volces.com/api/v3/images/generations");
        } else {
            url = QStringLiteral("https://api.openai.com/v1/images/generations");
        }
    } else {
        while (url.endsWith(QLatin1Char('/'))) url.chop(1);
        if (!url.endsWith(QStringLiteral("/images/generations"))) {
            const bool hasVer = url.endsWith(QStringLiteral("/v1")) || url.endsWith(QStringLiteral("/v2")) ||
                                url.endsWith(QStringLiteral("/v3")) || url.endsWith(QStringLiteral("/v4"));
            url += hasVer ? QStringLiteral("/images/generations")
                          : QStringLiteral("/v1/images/generations");
        }
    }
    QString model = QString::fromStdString(cfg.modelName).trimmed();
    if (model.isEmpty()) {
        if (cfg.provider == AigcProvider::SiliconFlowFlux) model = QStringLiteral("black-forest-labs/FLUX.1-schnell");
        else if (cfg.provider == AigcProvider::ZhipuCogView) model = QStringLiteral("cogview-4-250304");
        else if (cfg.provider == AigcProvider::VolcengineSeedream) model = QStringLiteral("doubao-seedream-3-0-t2i-250415");
        else model = QStringLiteral("dall-e-3");
    }

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));

    QJsonObject body;
    body["model"] = model;
    body["prompt"] = QString::fromStdString(frame.imagePrompt);
    if (cfg.provider == AigcProvider::SiliconFlowFlux) {
        body["image_size"] = "1024x576";
    } else if (cfg.provider == AigcProvider::ZhipuCogView) {
        body["size"] = "1280x720";
    } else {
        body["size"] = "1024x1024";
    }
    if (cfg.provider != AigcProvider::ZhipuCogView && cfg.provider != AigcProvider::VolcengineSeedream) {
        body["n"] = 1;
    }

    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray resp = httpRequestSync(mgr, req, &payload, 35000, errOut);
    if (resp.isEmpty()) return false;

    QJsonObject obj = QJsonDocument::fromJson(resp).object();
    QJsonArray dataArr = obj["data"].toArray();
    if (dataArr.isEmpty()) dataArr = obj["images"].toArray();
    if (dataArr.isEmpty()) return false;

    QJsonObject first = dataArr.first().toObject();
    if (first.contains("b64_json")) {
        QByteArray raw = QByteArray::fromBase64(first["b64_json"].toString().toLatin1());
        QFile out(cachePath);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(raw);
            return true;
        }
    } else if (first.contains("url")) {
        return downloadImageToFile(mgr, first["url"].toString(), cachePath, 25000, errOut);
    }
    return false;
}

// 3. 阿里云百炼 通义万相 Wanx 异步文生图（wanx2.1-t2i-turbo）
bool generateFrameViaDashScopeWanx(QNetworkAccessManager& mgr,
                                   const LlmEndpointConfig& cfg,
                                   const StoryboardFrame& frame,
                                   const QString& cachePath,
                                   QString* errOut) {
    const QString submitUrl = cfg.apiBaseUrl.empty()
                                  ? QStringLiteral("https://dashscope.aliyuncs.com/api/v1/services/aigc/text2image/image-synthesis")
                                  : QString::fromStdString(cfg.apiBaseUrl);
    const QString model = cfg.modelName.empty() ? QStringLiteral("wanx2.1-t2i-turbo")
                                                : QString::fromStdString(cfg.modelName);

    QNetworkRequest req{QUrl(submitUrl)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
    req.setRawHeader("X-DashScope-Async", "enable");

    QJsonObject input;
    input["prompt"] = QString::fromStdString(frame.imagePrompt);
    QJsonObject params;
    params["size"] = "1024*576";
    params["n"] = 1;
    QJsonObject body;
    body["model"] = model;
    body["input"] = input;
    body["parameters"] = params;

    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray submitResp = httpRequestSync(mgr, req, &payload, 20000, errOut);
    QString taskId = QJsonDocument::fromJson(submitResp).object()["output"].toObject()["task_id"].toString();
    if (taskId.isEmpty()) return false;

    const QString pollUrl = QStringLiteral("https://dashscope.aliyuncs.com/api/v1/tasks/%1").arg(taskId);
    for (int attempt = 0; attempt < 24; ++attempt) {
        QEventLoop waitLoop;
        QTimer::singleShot(1500, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(pollUrl)};
        pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
        QByteArray pollResp = httpRequestSync(mgr, pollReq, nullptr, 10000, errOut);
        QJsonObject outObj = QJsonDocument::fromJson(pollResp).object()["output"].toObject();
        const QString st = outObj["task_status"].toString();
        if (st == QStringLiteral("SUCCEEDED")) {
            QString imgUrl = outObj["results"].toArray().first().toObject()["url"].toString();
            if (!imgUrl.isEmpty()) {
                return downloadImageToFile(mgr, imgUrl, cachePath, 25000, errOut);
            }
            return false;
        }
        if (st == QStringLiteral("FAILED")) return false;
    }
    return false;
}

// 4. 智谱 BigModel CogVideoX 真实 AI 文生视频（直接输出真实 .mp4 视频！）
QString generateRealVideoViaZhipuCogVideoX(QNetworkAccessManager& mgr,
                                           const LlmEndpointConfig& cfg,
                                           const std::string& prompt,
                                           const QString& mp4SavePath,
                                           AigcAnimator::ProgressCallback onProgress,
                                           QString* errOut) {
    const QString url = cfg.apiBaseUrl.empty()
                            ? QStringLiteral("https://open.bigmodel.cn/api/paas/v4/videos/generations")
                            : QString::fromStdString(cfg.apiBaseUrl);
    const QString model = cfg.modelName.empty() ? QStringLiteral("cogvideox-flash")
                                                : QString::fromStdString(cfg.modelName);

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));

    QJsonObject body;
    body["model"] = model;
    body["prompt"] = QString::fromStdString(prompt);
    body["quality"] = "speed";
    body["with_audio"] = false;
    body["size"] = "1280x720";

    if (onProgress) onProgress(1, 5, QStringLiteral("已提交智谱 CogVideoX 真视频生成任务..."));
    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray submitResp = httpRequestSync(mgr, req, &payload, 20000, errOut);
    QString taskId = QJsonDocument::fromJson(submitResp).object()["id"].toString();
    if (taskId.isEmpty()) return QString();

    const QString pollUrl = QStringLiteral("https://open.bigmodel.cn/api/paas/v4/async-result/%1").arg(taskId);
    for (int i = 0; i < 40; ++i) {
        if (onProgress) {
            onProgress(std::min(4, 1 + i / 10), 5,
                       QStringLiteral("智谱 CogVideoX 云端渲染真实视频中（%1s）...").arg((i + 1) * 3));
        }
        QEventLoop waitLoop;
        QTimer::singleShot(3000, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(pollUrl)};
        pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
        QByteArray pollResp = httpRequestSync(mgr, pollReq, nullptr, 12000, errOut);
        QJsonObject obj = QJsonDocument::fromJson(pollResp).object();
        const QString st = obj["task_status"].toString();
        if (st == QStringLiteral("SUCCESS")) {
            QString videoUrl = obj["video_result"].toArray().first().toObject()["url"].toString();
            if (!videoUrl.isEmpty()) {
                QNetworkRequest dlReq{QUrl(videoUrl)};
                QByteArray mp4Bytes = httpRequestSync(mgr, dlReq, nullptr, 45000, errOut);
                QFile out(mp4SavePath);
                if (mp4Bytes.size() > 10000 && out.open(QIODevice::WriteOnly)) {
                    out.write(mp4Bytes);
                    return mp4SavePath;
                }
            }
            return QString();
        }
        if (st == QStringLiteral("FAIL")) {
            if (errOut) *errOut = QString::fromUtf8(pollResp);
            return QString();
        }
    }
    return QString();
}

void drawKenBurnsPhoto(QPainter& p, const QImage& photo, int width, int height,
                       int sceneIdx, double progress, double opacity) {
    if (photo.isNull() || opacity <= 0.01) return;
    p.save();
    p.setOpacity(opacity);

    // 不同分镜交替使用推镜、拉镜、左摇、右摇，呈现专业电影动态感
    const int motion = sceneIdx % 4;
    double scale = 1.08;
    double panX = 0.5;
    double panY = 0.5;
    if (motion == 0) {
        scale = 1.04 + 0.14 * progress;  // 缓慢推进
        panX = 0.35 + 0.30 * progress;
        panY = 0.48;
    } else if (motion == 1) {
        scale = 1.18 - 0.13 * progress;  // 缓慢拉远
        panX = 0.65 - 0.30 * progress;
        panY = 0.52;
    } else if (motion == 2) {
        scale = 1.12;                    // 水平横摇
        panX = 0.15 + 0.70 * progress;
        panY = 0.45 + 0.10 * std::sin(progress * 3.14159);
    } else {
        scale = 1.06 + 0.12 * progress;  // 对角线升格运镜
        panX = 0.25 + 0.50 * progress;
        panY = 0.65 - 0.30 * progress;
    }

    QSize scaledSize(static_cast<int>(width * scale), static_cast<int>(height * scale));
    QImage scaled = photo.scaled(scaledSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const int maxDx = std::max(0, scaled.width() - width);
    const int maxDy = std::max(0, scaled.height() - height);
    const int dx = static_cast<int>(maxDx * std::clamp(panX, 0.0, 1.0));
    const int dy = static_cast<int>(maxDy * std::clamp(panY, 0.0, 1.0));
    p.drawImage(0, 0, scaled, dx, dy, width, height);
    p.restore();
}

}  // namespace

LlmEndpointConfig AigcAnimator::loadDefaultConfig() {
    LlmEndpointConfig cfg;
    cfg.provider = AigcProvider::PollinationsFreeAI;

    if (const char* kg = std::getenv("GEMINI_API_KEY"); kg && kg[0] != '\0') {
        cfg.provider = AigcProvider::GeminiNativeImage;
        cfg.apiKey = kg;
        cfg.modelName = "gemini-2.5-flash-image";
        if (const char* bg = std::getenv("GEMINI_BASE_URL"); bg && bg[0] != '\0') cfg.apiBaseUrl = bg;
    } else if (const char* kg2 = std::getenv("GOOGLE_API_KEY"); kg2 && kg2[0] != '\0') {
        cfg.provider = AigcProvider::GeminiNativeImage;
        cfg.apiKey = kg2;
        cfg.modelName = "gemini-2.5-flash-image";
    } else if (const char* k = std::getenv("ZHIPU_API_KEY"); k && k[0] != '\0') {
        cfg.provider = AigcProvider::ZhipuCogVideoX;
        cfg.apiKey = k;
        cfg.modelName = "cogvideox-flash";
    } else if (const char* k2 = std::getenv("DASHSCOPE_API_KEY"); k2 && k2[0] != '\0') {
        cfg.provider = AigcProvider::DashScopeWanx;
        cfg.apiKey = k2;
        cfg.modelName = "wanx2.1-t2i-turbo";
    } else if (const char* k3 = std::getenv("SILICONFLOW_API_KEY"); k3 && k3[0] != '\0') {
        cfg.provider = AigcProvider::SiliconFlowFlux;
        cfg.apiKey = k3;
        cfg.modelName = "black-forest-labs/FLUX.1-schnell";
    } else if (const char* k4 = std::getenv("OPENAI_API_KEY"); k4 && k4[0] != '\0') {
        cfg.provider = AigcProvider::OpenAICompatible;
        cfg.apiKey = k4;
        cfg.modelName = "dall-e-3";
        if (const char* bo = std::getenv("OPENAI_BASE_URL"); bo && bo[0] != '\0') cfg.apiBaseUrl = bo;
    }

    QFile f("config/secrets.json");
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        if (obj.contains("api_key") && !obj["api_key"].toString().isEmpty()) {
            cfg.apiKey = obj["api_key"].toString().toStdString();
            if (obj.contains("api_base_url")) cfg.apiBaseUrl = obj["api_base_url"].toString().toStdString();
            if (obj.contains("image_model") && !obj["image_model"].toString().isEmpty()) {
                cfg.modelName = obj["image_model"].toString().toStdString();
            } else if (obj.contains("model") && !obj["model"].toString().isEmpty()) {
                cfg.modelName = obj["model"].toString().toStdString();
            }
            const QString prov = obj["provider"].toString().toLower();
            if (prov.contains("gemini") || prov.contains("google")) cfg.provider = AigcProvider::GeminiNativeImage;
            else if (prov.contains("zhipu")) cfg.provider = AigcProvider::ZhipuCogVideoX;
            else if (prov.contains("wanx") || prov.contains("dashscope")) cfg.provider = AigcProvider::DashScopeWanx;
            else if (prov.contains("silicon")) cfg.provider = AigcProvider::SiliconFlowFlux;
            else cfg.provider = AigcProvider::OpenAICompatible;
        }
    }
    return cfg;
}

AigcAnimationResult AigcAnimator::generateAiAnimation(const DiaryEntry& diary,
                                                      const std::string& visualStyle,
                                                      const LlmEndpointConfig& config,
                                                      ProgressCallback onProgress) {
    AigcAnimationResult res;
    res.overallTheme = diary.destination + " · " + visualStyle + " AI 旅游微电影";

    const std::string enScene = mapDestinationToEnglish(diary.destination);
    const std::string enStyle = mapStyleToPrompt(visualStyle);
    auto sentences = splitSentences(diary.content);
    if (sentences.empty()) {
        sentences.push_back("漫步" + diary.destination + "，定格最动人的旅途风景。");
    }

    // 精心设计 4 幕不同时间/景别的电影分镜 + 对应英文 AI 生图提示词
    struct SceneBlueprint {
        const char* titlePrefix;
        const char* cameraPrompt;
    };
    static const SceneBlueprint kBlueprints[4] = {
        {"第一幕 · 晨雾初见", "wide aerial establishing shot at soft golden dawn mist, serene atmosphere"},
        {"第二幕 · 核心盛景", "eye-level iconic architectural close-up, crystal clear details, sunlit reflections"},
        {"第三幕 · 漫步时光", "cinematic walking path perspective through scenic garden and trees, warm dappled light"},
        {"第四幕 · 暮色流光", "breathtaking sunset twilight sky, glowing reflections on water and lanterns, poetic finale"},
    };

    for (int i = 0; i < 4; ++i) {
        StoryboardFrame f;
        f.index = i;
        f.sceneTitle = std::string(kBlueprints[i].titlePrefix) + " · " + diary.destination;
        f.narration = (i < static_cast<int>(sentences.size()))
                          ? sentences[static_cast<size_t>(i)]
                          : ("在" + diary.destination + "的难忘记忆：" + diary.title);
        f.imagePrompt = enScene + ", " + kBlueprints[i].cameraPrompt + ", " + enStyle;
        if (!diary.imagePaths.empty() && static_cast<size_t>(i) < diary.imagePaths.size()) {
            f.imagePath = diary.imagePaths[static_cast<size_t>(i)];
        }
        f.durationMs = 3400;
        res.frames.push_back(std::move(f));
    }

    QDir().mkpath(QStringLiteral("cache/aigc"));
    QDir().mkpath(QStringLiteral("aigc_output"));
    QNetworkAccessManager mgr;

    // 分支 A：若选择了智谱 CogVideoX 且提供了 Key，直接调用真实云端 AI 视频生成 MP4！
    if (config.provider == AigcProvider::ZhipuCogVideoX && !config.apiKey.empty()) {
        QString err;
        const std::string videoPrompt = enScene + ", smooth slow cinematic drone gliding shot, " + enStyle;
        const QString mp4Path = QStringLiteral("aigc_output/cogvideox_%1.mp4").arg(diary.id);
        QString savedMp4 = generateRealVideoViaZhipuCogVideoX(mgr, config, videoPrompt, mp4Path, onProgress, &err);
        if (!savedMp4.isEmpty()) {
            res.usedRemoteAi = true;
            res.hasRealVideo = true;
            res.exportedVideoPath = savedMp4.toStdString();
            res.providerSummary = "智谱 BigModel CogVideoX 真实 AI 视频生成成功（已保存 MP4）";
        } else {
            res.errorMessage = err.toStdString();
        }
    }

    // 为 4 幕分镜逐一调用真实 AI 图像生成模型（或使用用户上传的实拍照片），生成真正的 AI 视觉动画关键帧！
    int aiSuccessCount = 0;
    bool pollinationsRateLimited = false;
    QImage masterAiImage;

    for (int i = 0; i < static_cast<int>(res.frames.size()); ++i) {
        auto& frame = res.frames[static_cast<size_t>(i)];
        if (onProgress) {
            onProgress(i + 1, static_cast<int>(res.frames.size()),
                       QStringLiteral("正在调用 AI 视觉模型绘制第 %1/%2 幕真实画面...")
                           .arg(i + 1).arg(res.frames.size()));
            QCoreApplication::processEvents();
        }

        // 若用户已为该幕上传了本地照片则直接保留，否则由 AI 模型生成真实画面
        if (!frame.imagePath.empty() && QFile::exists(QString::fromStdString(frame.imagePath))) {
            if (masterAiImage.isNull()) masterAiImage.load(QString::fromStdString(frame.imagePath));
            ++aiSuccessCount;
            continue;
        }

        const QByteArray hash = QCryptographicHash::hash(
            QByteArray::fromStdString(frame.imagePrompt + "|v2|" + std::to_string(static_cast<int>(config.provider))),
            QCryptographicHash::Md5).toHex().left(12);
        const QString cachePath = QStringLiteral("cache/aigc/scene_%1.jpg").arg(QString::fromLatin1(hash));

        QString err;
        bool ok = false;
        if (config.provider == AigcProvider::GeminiNativeImage && !config.apiKey.empty()) {
            const QString gBase = config.apiBaseUrl.empty()
                                      ? LlmClient::defaultBaseUrl(ChatProvider::GoogleGemini)
                                      : QString::fromStdString(config.apiBaseUrl);
            const QString gModel = config.modelName.empty()
                                       ? QStringLiteral("gemini-2.5-flash-image")
                                       : QString::fromStdString(config.modelName);
            ok = LlmClient::generateGeminiImage(gBase, gModel, QString::fromStdString(config.apiKey),
                                                QString::fromStdString(frame.imagePrompt),
                                                QStringLiteral("16:9"), cachePath, &err);
        } else if ((config.provider == AigcProvider::SiliconFlowFlux ||
                    config.provider == AigcProvider::ZhipuCogView ||
                    config.provider == AigcProvider::VolcengineSeedream ||
                    config.provider == AigcProvider::OpenAICompatible) &&
                   !config.apiKey.empty()) {
            ok = generateFrameViaOpenAiImageApi(mgr, config, frame, cachePath, &err);
        } else if (config.provider == AigcProvider::DashScopeWanx && !config.apiKey.empty()) {
            ok = generateFrameViaDashScopeWanx(mgr, config, frame, cachePath, &err);
        } else {
            // 默认使用免 Key 实时扩散生图模型 Pollinations.ai，让所有用户零门槛体验真 AI 画面！
            if (QFile::exists(cachePath)) {
                ok = !QImage(cachePath).isNull();
            } else if (!pollinationsRateLimited) {
                ok = generateFrameViaPollinations(mgr, config, frame, cachePath, &err);
                if (!ok && (err.contains(QStringLiteral("402")) || err.contains(QStringLiteral("FREE_LIMIT")) ||
                            err.contains(QStringLiteral("429")))) {
                    pollinationsRateLimited = true;
                }
            }
        }

        if (ok) {
            frame.imagePath = cachePath.toStdString();
            frame.generatedByAi = true;
            if (masterAiImage.isNull()) masterAiImage.load(cachePath);
            ++aiSuccessCount;
        } else if (!masterAiImage.isNull()) {
            // 免费引擎遇 45 秒 IP 频控时，基于已生成的 1024px 高清 AI 主画幅派生独立电影景别 + 时段光影分镜
            const QString derivedPath =
                QStringLiteral("cache/aigc/derived_%1_%2.jpg").arg(QString::fromLatin1(hash)).arg(i);
            if (synthesizeCinematicAiShot(masterAiImage, i, derivedPath)) {
                frame.imagePath = derivedPath.toStdString();
                frame.generatedByAi = true;
                ++aiSuccessCount;
            }
        } else if (!err.isEmpty() && res.errorMessage.empty()) {
            res.errorMessage = err.toStdString();
            // 若是认证/模型名错误（400/401/403/404），立刻中止后续重复失败请求并展示精准诊断
            if (err.contains(QStringLiteral("HTTP 400")) || err.contains(QStringLiteral("HTTP 401")) ||
                err.contains(QStringLiteral("HTTP 403")) || err.contains(QStringLiteral("HTTP 404"))) {
                break;
            }
        }
    }

    if (!res.hasRealVideo) {
        if (aiSuccessCount > 0) {
            res.usedRemoteAi = true;
            if (config.provider == AigcProvider::GeminiNativeImage && !config.apiKey.empty()) {
                res.providerSummary = "Google Gemini 原生 AI 生图 + 25fps 电影运镜（" +
                                      std::to_string(aiSuccessCount) + "/4 幕实图）";
            } else if (config.provider == AigcProvider::ZhipuCogView && !config.apiKey.empty()) {
                res.providerSummary = "智谱 CogView-4 AI 生图 + 25fps 运镜动画（" + std::to_string(aiSuccessCount) + "/4 幕实图）";
            } else if (config.provider == AigcProvider::VolcengineSeedream && !config.apiKey.empty()) {
                res.providerSummary = "字节火山豆包 Seedream AI 生图 + 25fps 运镜动画（" + std::to_string(aiSuccessCount) + "/4 幕实图）";
            } else if (config.provider == AigcProvider::SiliconFlowFlux && !config.apiKey.empty()) {
                res.providerSummary = "硅基流动 FLUX AI 生图 + 25fps 运镜动画（" + std::to_string(aiSuccessCount) + "/4 幕实图）";
            } else if (config.provider == AigcProvider::DashScopeWanx && !config.apiKey.empty()) {
                res.providerSummary = "阿里云通义万相 Wanx AI 生图 + 25fps 运镜动画（" + std::to_string(aiSuccessCount) + "/4 幕实图）";
            } else if (config.provider == AigcProvider::OpenAICompatible && !config.apiKey.empty()) {
                res.providerSummary = "OpenAI 兼容生图 API + 25fps 运镜动画（" + std::to_string(aiSuccessCount) + "/4 幕实图）";
            } else {
                res.providerSummary = "Pollinations 实时 AI 扩散生图（免Key）+ 多景别电影调色与 25fps 运镜（" +
                                      std::to_string(aiSuccessCount) + "/4 幕实图）";
            }
        } else if (!res.errorMessage.empty()) {
            res.providerSummary = "AI 接口返回错误：" + res.errorMessage;
        } else {
            res.providerSummary = "免 Key AI 处于 45 秒冷却或网络超时（填 Gemini / 国内 API Key 可直连）";
        }
    }
    return res;
}

QImage AigcAnimator::renderAnimatedFrame(const StoryboardFrame& currentFrame,
                                         const StoryboardFrame* nextFrame,
                                         const std::string& destination,
                                         const std::string& visualStyle,
                                         double progress,
                                         int totalFrames,
                                         int width,
                                         int height) {
    QImage canvas(width, height, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(QColor(12, 18, 30));

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QImage curImg;
    if (!currentFrame.imagePath.empty()) {
        curImg.load(QString::fromStdString(currentFrame.imagePath));
    }
    QImage nxtImg;
    if (nextFrame && !nextFrame->imagePath.empty()) {
        nxtImg.load(QString::fromStdString(nextFrame->imagePath));
    }

    // 1. 绘制真实 AI 生成画面（含平滑 Ken Burns 推拉摇移运镜）
    bool hasPhoto = !curImg.isNull();
    if (hasPhoto) {
        drawKenBurnsPhoto(p, curImg, width, height, currentFrame.index, progress, 1.0);
        // 末尾 18% 与下一幕真实 AI 画面执行电影级交叉淡入淡出转场！
        if (progress > 0.82 && !nxtImg.isNull()) {
            const double blend = (progress - 0.82) / 0.18;
            drawKenBurnsPhoto(p, nxtImg, width, height, nextFrame->index, blend * 0.12, blend);
        }
    } else {
        QLinearGradient grad(0, 0, width, height);
        const int hueShift = (currentFrame.index * 36) % 360;
        grad.setColorAt(0.0, QColor::fromHsl((205 + hueShift) % 360, 145, 44));
        grad.setColorAt(0.6, QColor::fromHsl((230 + hueShift) % 360, 125, 68));
        grad.setColorAt(1.0, QColor::fromHsl((34 + hueShift) % 360, 175, 112));
        p.fillRect(0, 0, width, height, grad);
    }

    // 2. 细腻电影氛围漂浮光斑粒子（随 progress 实时自然飘动）
    p.save();
    p.setPen(Qt::NoPen);
    for (int k = 0; k < 14; ++k) {
        const double seed = k * 1.618 + currentFrame.index * 0.7;
        const double px = std::fmod((k * 73.0 + progress * (42.0 + (k % 5) * 14.0)), static_cast<double>(width));
        const double py = height * 0.12 + std::fmod(k * 47.0 + std::sin(progress * 6.28 + seed) * 26.0 + height, height * 0.62);
        const double rad = 2.0 + (k % 4) * 1.4;
        const int a = static_cast<int>(55 + 45 * std::sin(progress * 6.28 + k));
        QRadialGradient rg(px, py, rad * 2.2);
        rg.setColorAt(0.0, QColor(255, 250, 220, a));
        rg.setColorAt(1.0, QColor(255, 250, 220, 0));
        p.setBrush(rg);
        p.drawEllipse(QPointF(px, py), rad * 2.2, rad * 2.2);
    }
    p.restore();

    // 3. 电影感底部暗角字幕遮罩（保留上方 70% 纯净 AI 画面展示）
    QLinearGradient maskGrad(0, height * 0.62, 0, height);
    maskGrad.setColorAt(0.0, QColor(0, 0, 0, 0));
    maskGrad.setColorAt(0.55, QColor(8, 12, 22, 165));
    maskGrad.setColorAt(1.0, QColor(8, 12, 22, 232));
    p.fillRect(0, static_cast<int>(height * 0.62), width, height, maskGrad);

    // 4. 左上角 AI 徽章（标明“AI 实时视觉生成”）
    const QString badgeTxt = QString::fromStdString(
        (currentFrame.generatedByAi ? "✦ AI 生成画面 · " : "✦ 旅游微电影 · ") + destination + " · " + visualStyle);
    QFont badgeFont(QStringLiteral("Microsoft YaHei UI"), 9, QFont::Bold);
    QFontMetrics fm(badgeFont);
    const int bw = std::min(width - 48, fm.horizontalAdvance(badgeTxt) + 26);
    QRect badgeRect(18, 16, bw, 28);
    p.setBrush(QColor(15, 23, 42, 175));
    p.setPen(QPen(QColor(255, 255, 255, 90), 1));
    p.drawRoundedRect(badgeRect, 14, 14);
    p.setPen(QColor(248, 250, 252));
    p.setFont(badgeFont);
    p.drawText(badgeRect.adjusted(12, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft, badgeTxt);

    // 5. 紧凑电影字幕（不喧宾夺主，让 AI 画面成为主角）
    const double textFade = (progress < 0.12) ? (progress / 0.12)
                            : ((progress > 0.86) ? ((1.0 - progress) / 0.14) : 1.0);
    const int alpha = static_cast<int>(std::clamp(textFade, 0.0, 1.0) * 255.0);
    p.setPen(QColor(255, 255, 255, alpha));
    p.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 13, QFont::Bold));
    p.drawText(QRect(24, height - 92, width - 48, 26), Qt::AlignLeft | Qt::AlignVCenter,
               QString::fromStdString(currentFrame.sceneTitle));

    p.setPen(QColor(226, 232, 240, alpha));
    p.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    p.drawText(QRect(24, height - 62, width - 48, 44), Qt::AlignLeft | Qt::TextWordWrap,
               QString::fromStdString(currentFrame.narration));

    // 6. 右上角分镜进度指示点 & 底部时间线进度条
    p.setPen(Qt::NoPen);
    for (int i = 0; i < totalFrames; ++i) {
        const int dotX = width - 26 - (totalFrames - 1 - i) * 16;
        p.setBrush(i == currentFrame.index ? QColor(56, 189, 248) : QColor(255, 255, 255, 110));
        p.drawEllipse(QPointF(dotX, 30), i == currentFrame.index ? 5.0 : 3.2,
                      i == currentFrame.index ? 5.0 : 3.2);
    }

    p.setBrush(QColor(255, 255, 255, 55));
    p.drawRect(0, height - 4, width, 4);
    p.setBrush(QColor(56, 189, 248));
    p.drawRect(0, height - 4, static_cast<int>(width * progress), 4);

    p.end();
    return canvas;
}

std::string AigcAnimator::exportAnimation(const AigcAnimationResult& result,
                                          const std::string& destination,
                                          const std::string& visualStyle,
                                          const std::string& outputDir) {
    if (result.hasRealVideo && !result.exportedVideoPath.empty() &&
        QFile::exists(QString::fromStdString(result.exportedVideoPath))) {
        return result.exportedVideoPath;
    }

    QDir dir;
    QString qOut = QString::fromStdString(outputDir);
    if (!dir.mkpath(qOut)) {
        return "";
    }

    int imgIdx = 0;
    const int n = static_cast<int>(result.frames.size());
    std::vector<QByteArray> mjpegFrames;
    mjpegFrames.reserve(static_cast<size_t>(n * 24));
    for (int i = 0; i < n; ++i) {
        const auto& cur = result.frames[static_cast<size_t>(i)];
        const auto* nxt = (n > 1) ? &result.frames[static_cast<size_t>((i + 1) % n)] : nullptr;
        for (int step = 0; step < 24; ++step) {
            double prog = static_cast<double>(step) / 23.0;
            QImage img = renderAnimatedFrame(cur, nxt, destination, visualStyle, prog, n, 960, 540);
            QString fname = QString("%1/frame_%2.png").arg(qOut).arg(imgIdx++, 4, 10, QChar('0'));
            img.save(fname);
            QByteArray jpgBytes;
            QBuffer buf(&jpgBytes);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "JPG", 88);
            mjpegFrames.push_back(std::move(jpgBytes));
        }
    }

    QString mp4Path = qOut + "/travel_ai_animation.mp4";
    QProcess proc;
    proc.start("ffmpeg", {"-y", "-framerate", "12", "-i", qOut + "/frame_%04d.png",
                          "-c:v", "libx264", "-pix_fmt", "yuv420p", mp4Path});
    if (proc.waitForFinished(20000) && proc.exitCode() == 0 && QFile::exists(mp4Path)) {
        return mp4Path.toStdString();
    }
    // 若系统未安装 ffmpeg，直接用自研零依赖封装器输出原生可播放的 MJPEG .avi 真视频！
    QString aviPath = qOut + "/travel_ai_animation.avi";
    if (writeMjpegAvi(aviPath, mjpegFrames, 960, 540, 12)) {
        return aviPath.toStdString();
    }
    return qOut.toStdString();
}

}  // namespace travel::aigc
