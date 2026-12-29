#include "aigc/aigc_animator.h"
#include "aigc/llm_client.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QHash>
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
        {"厦门大学", "Xiamen University Furong Lake, Jiageng traditional orange-roofed coastal campus, palm trees, golden sunlight"},
        {"复旦", "Shanghai Fudan University Kwang Hua Twin Towers, autumn ginkgo avenue, classic brick campus"},
        {"张家界", "Zhangjiajie National Forest Park towering sandstone pillar mountains floating in morning mist"},
        {"兵马俑", "Xi'an Terracotta Warriors ancient Chinese grand historical museum hall, warm dramatic lighting"},
        {"乌镇", "Wuzhen Jiangnan water town canals, stone arch bridge, wooden boats, glowing warm lanterns at dusk"},
        {"丽江", "Lijiang Old Town traditional Naxi wooden rooftops, flowing canal, Jade Dragon Snow Mountain in background"},
        {"平遥", "Pingyao Ancient City Ming Dynasty grey brick courtyard walls, red lanterns, sunset over ancient city wall"},
        {"慕田峪", "Mutianyu Great Wall of China winding across lush green mountain ridges with watchtowers"},
        {"长城", "Great Wall of China winding dramatically across misty mountain ridges at golden hour"},
        {"漓江", "Guilin Li River misty karst limestone peaks, bamboo raft gliding over emerald river water"},
        {"桂林", "Guilin karst limestone hills mirrored in tranquil emerald river water with morning mist"},
        {"成都", "Chengdu traditional bamboo teahouse courtyard, Jinli red lanterns, lush bamboo grove, giant panda sanctuary"},
        {"重庆", "Chongqing Hongyadong glowing cliffside stilt houses at twilight, Yangtze River reflections, futuristic skyline"},
        {"上海", "Shanghai Bund historic neoclassical architecture across Huangpu River facing glowing Lujiazui twilight skyline"},
        {"南京", "Nanjing Zhongshan scenic golden autumn sycamore avenue, Ming Xiaoling stone path, Qinhuai river lanterns"},
        {"苏州", "Suzhou classical Chinese garden Humble Administrator Garden pavilions, lotus pond, white walls and black tiles"},
        {"大理", "Dali Erhai Lake crystal blue water, Cangshan snow-capped peaks, serene white waterfront corridor"},
        {"洱海", "Dali Erhai Lake panoramic sunrise reflections, coastal promenade, drifting white clouds over Cangshan Mountain"},
        {"拉萨", "Lhasa Potala Palace towering white and crimson Tibetan fortress against deep sapphire Himalayan sky"},
        {"布达拉宫", "Potala Palace in Lhasa glowing in golden plateau sunlight, prayer flags fluttering against blue sky"},
        {"敦煌", "Dunhuang Mingsha Mountain sweeping golden desert sand dunes, Crescent Spring oasis under amber sunset"},
        {"莫高窟", "Dunhuang Mogao Grottoes ancient nine-story cliffside temple carved into sunlit desert sandstone"},
        {"青岛", "Qingdao coastal European red-tiled roofs, azure Yellow Sea coastline, golden sunset over Zhanqiao Pier"},
        {"哈尔滨", "Harbin Saint Sophia Cathedral Byzantine onion dome in gentle winter snowfall, glowing golden streetlights"},
        {"武汉", "Wuhan University historic green-tiled palace roofs framed by blooming pink cherry blossom sakura trees"},
        {"长沙", "Changsha Orange Isle Xiangjiang River dusk skyline, glowing crimson YueLu autumn maple leaves"},
        {"三亚", "Sanya tropical turquoise ocean bay, swaying coconut palm trees, soft white sand beach at golden sunset"},
        {"香港", "Hong Kong Victoria Harbour glittering night skyline from Peak Tram viewpoint, Star Ferry crossing shimmering water"},
        {"长白山", "Changbai Mountain Tianchi volcanic crater sapphire lake surrounded by snow-dusted alpine ridges"},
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
                           QString* errorOut = nullptr,
                           int* httpStatusOut = nullptr) {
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

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatusOut) *httpStatusOut = status;

    QByteArray data;
    if (reply->error() == QNetworkReply::NoError && (status == 0 || (status >= 200 && status < 300))) {
        data = reply->readAll();
    } else if (errorOut) {
        const QByteArray rawErr = reply->readAll();
        *errorOut = QStringLiteral("HTTP %1 | %2 | %3")
                        .arg(status)
                        .arg(reply->errorString())
                        .arg(QString::fromUtf8(rawErr.left(320)));
    }
    reply->deleteLater();
    return data;
}

// 统一解析 AIGC 端点地址：防止切换平台后沿用旧厂商的官方地址（如 Gemini -> 智谱残留 googleapis.com）导致 HTTP 401，
// 并自动补全缺失的子路径（如 /api/paas/v4 -> /api/paas/v4/videos/generations）
QString resolveAigcEndpointUrl(const std::string& rawBase,
                               const QString& defaultFullUrl,
                               const QString& requiredSuffix) {
    QString url = QString::fromStdString(rawBase).trimmed();
    if (url.isEmpty()) return defaultFullUrl;

    if (LlmClient::isOfficialDefaultBaseUrl(url)) {
        const QString defHost = QUrl(defaultFullUrl).host().toLower();
        const QString curHost = QUrl(url).host().toLower();
        if (!defHost.isEmpty() && curHost != defHost) {
            return defaultFullUrl;
        }
    }
    while (url.endsWith(QLatin1Char('/'))) url.chop(1);
    if (!requiredSuffix.isEmpty() && !url.endsWith(requiredSuffix)) {
        // 若用户传入的是另一类子路径（如 /chat/completions 或 /images/generations），先裁掉再拼目标子路径
        for (const QString& other : {QStringLiteral("/chat/completions"),
                                     QStringLiteral("/images/generations"),
                                     QStringLiteral("/videos/generations"),
                                     QStringLiteral("/models")}) {
            if (url.endsWith(other)) {
                url.chop(other.size());
                break;
            }
        }
        url += requiredSuffix;
    }
    return url;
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
    const QString key = LlmClient::sanitizeApiKey(QString::fromStdString(cfg.apiKey));
    QString defUrl;
    if (cfg.provider == AigcProvider::SiliconFlowFlux) {
        defUrl = QStringLiteral("https://api.siliconflow.cn/v1/images/generations");
    } else if (cfg.provider == AigcProvider::ZhipuCogView) {
        defUrl = QStringLiteral("https://open.bigmodel.cn/api/paas/v4/images/generations");
    } else if (cfg.provider == AigcProvider::VolcengineSeedream) {
        defUrl = QStringLiteral("https://ark.cn-beijing.volces.com/api/v3/images/generations");
    } else {
        defUrl = QStringLiteral("https://api.openai.com/v1/images/generations");
    }
    QString url = resolveAigcEndpointUrl(cfg.apiBaseUrl, defUrl, QStringLiteral("/images/generations"));
    QString model = QString::fromStdString(cfg.modelName).trimmed();
    if (model.isEmpty()) {
        if (cfg.provider == AigcProvider::SiliconFlowFlux) model = QStringLiteral("black-forest-labs/FLUX.1-schnell");
        else if (cfg.provider == AigcProvider::ZhipuCogView) model = QStringLiteral("cogview-3-flash");
        else if (cfg.provider == AigcProvider::VolcengineSeedream) model = QStringLiteral("doubao-seedream-3-0-t2i-250415");
        else model = QStringLiteral("dall-e-3");
    }

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + key.toUtf8());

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
    int status = 0;
    QByteArray resp = httpRequestSync(mgr, req, &payload, 35000, errOut, &status);
    if (resp.isEmpty() && status == 401 && cfg.provider == AigcProvider::ZhipuCogView) {
        const QString jwt = LlmClient::buildZhipuJwtToken(key);
        if (!jwt.isEmpty()) {
            req.setRawHeader("Authorization", QByteArray("Bearer ") + jwt.toUtf8());
            resp = httpRequestSync(mgr, req, &payload, 35000, errOut, &status);
        }
    }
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

// 从 HTTP 原始错误字符串中提炼最精炼的中文/状态码错误摘要（绝不笼统隐藏为“云端暂不可用”）
QString extractConciseApiError(const std::string& rawErr) {
    QString s = QString::fromStdString(rawErr).simplified();
    if (s.isEmpty()) return QStringLiteral("请求超时或返回空响应");

    QString httpPart;
    const int httpPos = s.indexOf(QStringLiteral("HTTP "));
    if (httpPos >= 0) {
        const int sep = s.indexOf(QLatin1Char('|'), httpPos);
        httpPart = (sep > httpPos) ? s.mid(httpPos, sep - httpPos).trimmed()
                                   : s.mid(httpPos, 10).trimmed();
    }

    // 尝试提取 JSON 响应体中的 error.code + error.message
    const int jsonStart = s.indexOf(QLatin1Char('{'));
    if (jsonStart >= 0) {
        const QByteArray jb = s.mid(jsonStart).toUtf8();
        QJsonDocument doc = QJsonDocument::fromJson(jb);
        if (doc.isObject()) {
            QJsonObject root = doc.object();
            QJsonObject errObj = root["error"].toObject();
            QString code = errObj["code"].toString();
            if (code.isEmpty() && errObj["code"].isDouble()) {
                code = QString::number(errObj["code"].toInt());
            }
            if (code.isEmpty()) code = root["code"].toString();
            QString msg = errObj["message"].toString().trimmed();
            if (msg.isEmpty()) msg = root["message"].toString().trimmed();
            if (msg.isEmpty()) msg = root["msg"].toString().trimmed();
            if (!msg.isEmpty()) {
                if (msg.size() > 72) msg = msg.left(72) + QStringLiteral("…");
                QString out;
                if (!httpPart.isEmpty()) out += httpPart + QStringLiteral(" · ");
                if (!code.isEmpty()) out += QStringLiteral("[%1] ").arg(code);
                out += msg;
                return out;
            }
        }
    }
    if (s.size() > 92) s = s.left(92) + QStringLiteral("…");
    return s;
}

// 4. 智谱 BigModel CogVideoX 真实 AI 文生/图生视频（直接输出真实 .mp4 视频！）
QString generateRealVideoViaZhipuCogVideoX(QNetworkAccessManager& mgr,
                                           const LlmEndpointConfig& cfg,
                                           const std::string& prompt,
                                           const QString& refImageDataUri,
                                           const QString& mp4SavePath,
                                           AigcAnimator::ProgressCallback onProgress,
                                           QString* errOut) {
    const QString key = LlmClient::sanitizeApiKey(QString::fromStdString(cfg.apiKey));
    const QString defUrl = QStringLiteral("https://open.bigmodel.cn/api/paas/v4/videos/generations");
    const QString url = resolveAigcEndpointUrl(cfg.apiBaseUrl, defUrl, QStringLiteral("/videos/generations"));
    QString model = cfg.modelName.empty() ? QStringLiteral("cogvideox-flash")
                                          : QString::fromStdString(cfg.modelName).trimmed();
    // 防止跨页同步带来的对话/生图模型名（如 glm-4-flash / gemini-2.5-flash-image）被误传给视频接口引发 1211 报错
    if (!model.contains(QStringLiteral("cogvideo"), Qt::CaseInsensitive) &&
        !model.contains(QStringLiteral("vidu"), Qt::CaseInsensitive)) {
        model = QStringLiteral("cogvideox-flash");
    }

    QJsonObject body;
    body["model"] = model;
    body["prompt"] = QString::fromStdString(prompt);
    if (!refImageDataUri.isEmpty()) {
        body["image_url"] = refImageDataUri;
    }
    if (model != QStringLiteral("cogvideox-flash")) {
        body["quality"] = "speed";
        body["with_audio"] = true;
        body["size"] = "1920x1080";
        body["fps"] = 30;
    } else {
        // cogvideox-flash 免费高速模型仅传官方最稳参数，彻底避免 fps/size 参数校验报 1210/1214
        body["with_audio"] = true;
    }

    if (onProgress) {
        onProgress(1, 5, QStringLiteral("已提交智谱 %1 真视频生成任务...").arg(model));
        QCoreApplication::processEvents();
    }

    QString activeToken = key;
    auto sendPost = [&](const QByteArray& pl, const QString& tok, int* statusOut) {
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        req.setRawHeader("Authorization", QByteArray("Bearer ") + tok.toUtf8());
        return httpRequestSync(mgr, req, &pl, 25000, errOut, statusOut);
    };

    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    int status = 0;
    QByteArray submitResp = sendPost(payload, activeToken, &status);
    if (submitResp.isEmpty() && status == 401) {
        const QString jwt = LlmClient::buildZhipuJwtToken(key);
        if (!jwt.isEmpty()) {
            activeToken = jwt;
            submitResp = sendPost(payload, activeToken, &status);
        }
    }
    // 若因可选参数（如 with_audio）被部分版本网关返回 HTTP 400，自动退回最简两字段 {model, prompt} 重试一次！
    if (submitResp.isEmpty() && status == 400) {
        QJsonObject minBody;
        minBody["model"] = model;
        minBody["prompt"] = QString::fromStdString(prompt);
        payload = QJsonDocument(minBody).toJson(QJsonDocument::Compact);
        submitResp = sendPost(payload, activeToken, &status);
    }

    QJsonObject submitObj = QJsonDocument::fromJson(submitResp).object();
    QString taskId = submitObj["id"].toString();
    if (taskId.isEmpty()) taskId = submitObj["task_id"].toString();
    if (taskId.isEmpty()) {
        if (errOut && (errOut->isEmpty() || !submitResp.isEmpty())) {
            *errOut = QStringLiteral("HTTP %1 | %2").arg(status).arg(QString::fromUtf8(submitResp.left(320)));
        }
        return QString();
    }

    QString pollBase = url;
    if (pollBase.endsWith(QStringLiteral("/videos/generations"))) {
        pollBase.chop(QStringLiteral("/videos/generations").size());
    }
    const QString pollUrl = QStringLiteral("%1/async-result/%2").arg(pollBase, taskId);
    for (int i = 0; i < 75; ++i) {
        if (onProgress) {
            onProgress(std::min(4, 1 + i / 18), 5,
                       QStringLiteral("智谱 %1 云端渲染真视频中（已等待 %2s）...").arg(model).arg((i + 1) * 3));
            QCoreApplication::processEvents();
        }
        QEventLoop waitLoop;
        QTimer::singleShot(3000, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(pollUrl)};
        pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + activeToken.toUtf8());
        int pollStatus = 0;
        QString pollErr;
        QByteArray pollResp = httpRequestSync(mgr, pollReq, nullptr, 15000, &pollErr, &pollStatus);
        if (pollResp.isEmpty()) {
            if (pollStatus == 401 || pollStatus == 403) {
                if (errOut) *errOut = pollErr;
                return QString();
            }
            continue;
        }
        QJsonObject obj = QJsonDocument::fromJson(pollResp).object();
        const QString st = obj["task_status"].toString();
        if (st == QStringLiteral("SUCCESS")) {
            QString videoUrl = obj["video_result"].toArray().first().toObject()["url"].toString();
            if (!videoUrl.isEmpty()) {
                if (onProgress) {
                    onProgress(4, 5, QStringLiteral("智谱真视频已生成，正在下载高清 MP4..."));
                    QCoreApplication::processEvents();
                }
                QNetworkRequest dlReq{QUrl(videoUrl)};
                dlReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
                QString dlErr;
                QByteArray mp4Bytes = httpRequestSync(mgr, dlReq, nullptr, 60000, &dlErr);
                QFile out(mp4SavePath);
                if (mp4Bytes.size() > 10000 && out.open(QIODevice::WriteOnly)) {
                    out.write(mp4Bytes);
                    return mp4SavePath;
                }
                if (errOut) *errOut = QStringLiteral("下载智谱生成的 MP4 失败：%1").arg(dlErr);
                return QString();
            }
            if (errOut) *errOut = QStringLiteral("智谱任务成功但未返回 video_result.url：%1").arg(QString::fromUtf8(pollResp.left(240)));
            return QString();
        }
        if (st == QStringLiteral("FAIL")) {
            if (errOut) *errOut = QStringLiteral("智谱云端生成失败：%1").arg(QString::fromUtf8(pollResp.left(260)));
            return QString();
        }
    }
    if (errOut) *errOut = QStringLiteral("智谱免费视频队列等待超时（>225s），任务ID: %1，稍后重试").arg(taskId);
    return QString();
}

// 5. 阿里云百炼 通义万相 Wanx 2.1 真实 AI 文生/图生视频（输出真实 .mp4）
QString generateRealVideoViaDashScopeWanx(QNetworkAccessManager& mgr,
                                          const LlmEndpointConfig& cfg,
                                          const std::string& prompt,
                                          const QString& refImageDataUri,
                                          const QString& mp4SavePath,
                                          AigcAnimator::ProgressCallback onProgress,
                                          QString* errOut) {
    const QString url = cfg.apiBaseUrl.empty()
                            ? QStringLiteral("https://dashscope.aliyuncs.com/api/v1/services/aigc/video-generation/video-synthesis")
                            : QString::fromStdString(cfg.apiBaseUrl);
    const QString model = cfg.modelName.empty() ? QStringLiteral("wanx2.1-t2v-turbo")
                                                : QString::fromStdString(cfg.modelName);

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
    req.setRawHeader("X-DashScope-Async", "enable");

    QJsonObject input;
    input["prompt"] = QString::fromStdString(prompt);
    if (!refImageDataUri.isEmpty() && model.contains(QStringLiteral("i2v"), Qt::CaseInsensitive)) {
        input["img_url"] = refImageDataUri;
    }
    QJsonObject params;
    params["size"] = "1280*720";
    params["prompt_extend"] = true;
    QJsonObject body;
    body["model"] = model;
    body["input"] = input;
    body["parameters"] = params;

    if (onProgress) {
        onProgress(1, 5, QStringLiteral("已提交阿里云通义万相 Wanx 2.1 真视频任务..."));
        QCoreApplication::processEvents();
    }
    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray submitResp = httpRequestSync(mgr, req, &payload, 20000, errOut);
    QString taskId = QJsonDocument::fromJson(submitResp).object()["output"].toObject()["task_id"].toString();
    if (taskId.isEmpty()) {
        if (errOut && errOut->isEmpty()) *errOut = QString::fromUtf8(submitResp.left(260));
        return QString();
    }

    const QString pollUrl = QStringLiteral("https://dashscope.aliyuncs.com/api/v1/tasks/%1").arg(taskId);
    for (int i = 0; i < 45; ++i) {
        if (onProgress) {
            onProgress(std::min(4, 1 + i / 11), 5,
                       QStringLiteral("阿里云通义万相云端生成真视频中（%1s）...").arg((i + 1) * 3));
            QCoreApplication::processEvents();
        }
        QEventLoop waitLoop;
        QTimer::singleShot(3000, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(pollUrl)};
        pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
        QByteArray pollResp = httpRequestSync(mgr, pollReq, nullptr, 12000, errOut);
        QJsonObject outObj = QJsonDocument::fromJson(pollResp).object()["output"].toObject();
        const QString st = outObj["task_status"].toString();
        if (st == QStringLiteral("SUCCEEDED")) {
            QString videoUrl = outObj["video_url"].toString();
            if (!videoUrl.isEmpty()) {
                QNetworkRequest dlReq{QUrl(videoUrl)};
                dlReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
                QByteArray mp4Bytes = httpRequestSync(mgr, dlReq, nullptr, 60000, errOut);
                QFile out(mp4SavePath);
                if (mp4Bytes.size() > 10000 && out.open(QIODevice::WriteOnly)) {
                    out.write(mp4Bytes);
                    return mp4SavePath;
                }
            }
            return QString();
        }
        if (st == QStringLiteral("FAILED") || st == QStringLiteral("CANCELED")) {
            if (errOut) *errOut = QString::fromUtf8(pollResp.left(260));
            return QString();
        }
    }
    return QString();
}

// 6. 硅基流动 Wan2.1 真实 AI 文生/图生视频（输出真实 .mp4）
QString generateRealVideoViaSiliconFlowWan(QNetworkAccessManager& mgr,
                                           const LlmEndpointConfig& cfg,
                                           const std::string& prompt,
                                           const QString& refImageDataUri,
                                           const QString& mp4SavePath,
                                           AigcAnimator::ProgressCallback onProgress,
                                           QString* errOut) {
    const QString submitUrl = cfg.apiBaseUrl.empty()
                                  ? QStringLiteral("https://api.siliconflow.cn/v1/video/submit")
                                  : QString::fromStdString(cfg.apiBaseUrl);
    const QString model = cfg.modelName.empty() ? QStringLiteral("Wan-AI/Wan2.1-T2V-14B-Turbo")
                                                : QString::fromStdString(cfg.modelName);

    QNetworkRequest req{QUrl(submitUrl)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));

    QJsonObject body;
    body["model"] = model;
    body["prompt"] = QString::fromStdString(prompt);
    body["image_size"] = "1280x720";
    if (!refImageDataUri.isEmpty() && model.contains(QStringLiteral("i2v"), Qt::CaseInsensitive)) {
        body["image"] = refImageDataUri;
    }

    if (onProgress) {
        onProgress(1, 5, QStringLiteral("已提交硅基流动 Wan2.1 真视频任务..."));
        QCoreApplication::processEvents();
    }
    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray submitResp = httpRequestSync(mgr, req, &payload, 20000, errOut);
    QString requestId = QJsonDocument::fromJson(submitResp).object()["requestId"].toString();
    if (requestId.isEmpty()) {
        if (errOut && errOut->isEmpty()) *errOut = QString::fromUtf8(submitResp.left(260));
        return QString();
    }

    const QString statusUrl = QStringLiteral("https://api.siliconflow.cn/v1/video/status");
    for (int i = 0; i < 45; ++i) {
        if (onProgress) {
            onProgress(std::min(4, 1 + i / 11), 5,
                       QStringLiteral("硅基流动 Wan2.1 云端渲染真视频中（%1s）...").arg((i + 1) * 3));
            QCoreApplication::processEvents();
        }
        QEventLoop waitLoop;
        QTimer::singleShot(3000, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(statusUrl)};
        pollReq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
        QJsonObject pollBody;
        pollBody["requestId"] = requestId;
        QByteArray pollPayload = QJsonDocument(pollBody).toJson(QJsonDocument::Compact);
        QByteArray pollResp = httpRequestSync(mgr, pollReq, &pollPayload, 12000, errOut);
        QJsonObject obj = QJsonDocument::fromJson(pollResp).object();
        const QString st = obj["status"].toString();
        if (st == QStringLiteral("Succeed")) {
            QString videoUrl = obj["results"].toObject()["videos"].toArray().first().toObject()["url"].toString();
            if (!videoUrl.isEmpty()) {
                QNetworkRequest dlReq{QUrl(videoUrl)};
                dlReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
                QByteArray mp4Bytes = httpRequestSync(mgr, dlReq, nullptr, 60000, errOut);
                QFile out(mp4SavePath);
                if (mp4Bytes.size() > 10000 && out.open(QIODevice::WriteOnly)) {
                    out.write(mp4Bytes);
                    return mp4SavePath;
                }
            }
            return QString();
        }
        if (st == QStringLiteral("Failed")) {
            if (errOut) *errOut = QString::fromUtf8(pollResp.left(260));
            return QString();
        }
    }
    return QString();
}

// 7. 字节火山方舟 豆包 Seedance 真实 AI 文生/图生视频（输出真实 .mp4）
QString generateRealVideoViaVolcengineSeedance(QNetworkAccessManager& mgr,
                                               const LlmEndpointConfig& cfg,
                                               const std::string& prompt,
                                               const QString& refImageDataUri,
                                               const QString& mp4SavePath,
                                               AigcAnimator::ProgressCallback onProgress,
                                               QString* errOut) {
    QString submitUrl = cfg.apiBaseUrl.empty()
                            ? QStringLiteral("https://ark.cn-beijing.volces.com/api/v3/contents/generations/tasks")
                            : QString::fromStdString(cfg.apiBaseUrl);
    while (submitUrl.endsWith(QLatin1Char('/'))) submitUrl.chop(1);
    const QString model = cfg.modelName.empty() ? QStringLiteral("doubao-seedance-1-0-lite-t2v-250428")
                                                : QString::fromStdString(cfg.modelName);

    QNetworkRequest req{QUrl(submitUrl)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));

    QJsonObject textItem;
    textItem["type"] = "text";
    textItem["text"] = QString::fromStdString(prompt) + QStringLiteral(" --ratio 16:9 --dur 5");
    QJsonArray contentArr{textItem};
    if (!refImageDataUri.isEmpty()) {
        QJsonObject imgUrlObj;
        imgUrlObj["url"] = refImageDataUri;
        QJsonObject imgItem;
        imgItem["type"] = "image_url";
        imgItem["image_url"] = imgUrlObj;
        contentArr.append(imgItem);
    }
    QJsonObject body;
    body["model"] = model;
    body["content"] = contentArr;

    if (onProgress) {
        onProgress(1, 5, QStringLiteral("已提交字节豆包 Seedance 真视频任务..."));
        QCoreApplication::processEvents();
    }
    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray submitResp = httpRequestSync(mgr, req, &payload, 20000, errOut);
    QString taskId = QJsonDocument::fromJson(submitResp).object()["id"].toString();
    if (taskId.isEmpty()) {
        if (errOut && errOut->isEmpty()) *errOut = QString::fromUtf8(submitResp.left(260));
        return QString();
    }

    const QString pollUrl = submitUrl + QStringLiteral("/") + taskId;
    for (int i = 0; i < 45; ++i) {
        if (onProgress) {
            onProgress(std::min(4, 1 + i / 11), 5,
                       QStringLiteral("字节豆包 Seedance 云端渲染真视频中（%1s）...").arg((i + 1) * 3));
            QCoreApplication::processEvents();
        }
        QEventLoop waitLoop;
        QTimer::singleShot(3000, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(pollUrl)};
        pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(cfg.apiKey));
        QByteArray pollResp = httpRequestSync(mgr, pollReq, nullptr, 12000, errOut);
        QJsonObject obj = QJsonDocument::fromJson(pollResp).object();
        const QString st = obj["status"].toString();
        if (st == QStringLiteral("succeeded")) {
            QString videoUrl = obj["content"].toObject()["video_url"].toString();
            if (!videoUrl.isEmpty()) {
                QNetworkRequest dlReq{QUrl(videoUrl)};
                dlReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
                QByteArray mp4Bytes = httpRequestSync(mgr, dlReq, nullptr, 60000, errOut);
                QFile out(mp4SavePath);
                if (mp4Bytes.size() > 10000 && out.open(QIODevice::WriteOnly)) {
                    out.write(mp4Bytes);
                    return mp4SavePath;
                }
            }
            return QString();
        }
        if (st == QStringLiteral("failed") || st == QStringLiteral("canceled")) {
            if (errOut) *errOut = QString::fromUtf8(pollResp.left(260));
            return QString();
        }
    }
    return QString();
}

// 轻量级内存图像缓存：避免 30fps 逐帧从磁盘解码导致的卡顿与抖动
const QImage& loadCachedFrameImage(const std::string& path) {
    static QHash<QString, QImage> sCache;
    static const QImage sEmpty;
    if (path.empty()) return sEmpty;
    const QString key = QString::fromStdString(path);
    auto it = sCache.constFind(key);
    if (it != sCache.constEnd()) return it.value();
    if (sCache.size() > 24) sCache.clear();
    QImage img(key);
    if (img.isNull()) return sEmpty;
    return sCache.insert(key, std::move(img)).value();
}

inline double smoothstep(double t) {
    const double x = std::clamp(t, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}

enum class ScenePhysicsKind {
    Snowfall,
    WaterRipples,
    FallingSakura,
    FallingGinkgo,
    CloudSeaRays
};

ScenePhysicsKind detectScenePhysics(const std::string& dest) {
    auto has = [&](const char* kw) { return dest.find(kw) != std::string::npos; };
    if (has("故宫") || has("哈尔滨") || has("雪山") || has("长白山") || has("冰")) {
        return ScenePhysicsKind::Snowfall;
    }
    if (has("武汉") || has("樱花") || has("厦门大学")) {
        return ScenePhysicsKind::FallingSakura;
    }
    if (has("邮电") || has("北邮") || has("清华") || has("北大") || has("南京") || has("复旦") || has("银杏")) {
        return ScenePhysicsKind::FallingGinkgo;
    }
    if (has("西湖") || has("乌镇") || has("九寨沟") || has("漓江") || has("桂林") || has("洱海") ||
        has("大理") || has("三亚") || has("鼓浪屿") || has("香港") || has("青岛") || has("苏州") ||
        has("颐和园") || has("昆明湖") || has("海") || has("湖")) {
        return ScenePhysicsKind::WaterRipples;
    }
    return ScenePhysicsKind::CloudSeaRays;
}

// 子像素平滑无人机航拍运镜（Smoothstep 贝塞尔缓动 + 微倾斜呼吸感，彻底告别阶梯式 PPT 滑动）
void drawDroneCinemaShot(QPainter& p, const QImage& photo, int width, int height,
                         int sceneIdx, double progress, double globalTime, double opacity) {
    if (photo.isNull() || opacity <= 0.005) return;
    p.save();
    p.setOpacity(opacity);

    const double e = smoothstep(progress);
    const int motion = sceneIdx % 4;
    double zoom = 1.12;
    double panX = 0.5;
    double panY = 0.5;
    double rollDeg = 0.0;

    if (motion == 0) {
        // 缓推航拍：优雅推进并轻微右移
        zoom = 1.07 + 0.14 * e;
        panX = 0.34 + 0.32 * e;
        panY = 0.48 + 0.03 * std::sin(globalTime * 1.1);
        rollDeg = -0.45 + 0.90 * e;
    } else if (motion == 1) {
        // 拉镜全景揭示：柔和后撤舒展
        zoom = 1.22 - 0.14 * e;
        panX = 0.66 - 0.32 * e;
        panY = 0.52 - 0.04 * e;
        rollDeg = 0.45 - 0.85 * e;
    } else if (motion == 2) {
        // 电影跟拍横移：S 型弧线低空滑行
        zoom = 1.14 + 0.04 * std::sin(e * 3.14159);
        panX = 0.16 + 0.68 * e;
        panY = 0.46 + 0.08 * std::sin(e * 3.14159);
        rollDeg = 0.35 * std::sin(e * 3.14159);
    } else {
        // 对角升格俯冲：浪漫收尾运镜
        zoom = 1.08 + 0.13 * e;
        panX = 0.24 + 0.52 * e;
        panY = 0.64 - 0.28 * e;
        rollDeg = -0.35 + 0.70 * e;
    }

    // 计算覆盖目标画幅的子像素浮点源矩形（零整数抖动，丝滑 30fps）
    const double pw = static_cast<double>(photo.width());
    const double ph = static_cast<double>(photo.height());
    const double targetAspect = static_cast<double>(width) / static_cast<double>(height);
    const double srcAspect = pw / ph;

    double baseW = pw;
    double baseH = ph;
    if (srcAspect > targetAspect) {
        baseW = ph * targetAspect;
    } else {
        baseH = pw / targetAspect;
    }

    const double cropW = baseW / zoom;
    const double cropH = baseH / zoom;
    const double maxOffsetX = std::max(0.0, pw - cropW);
    const double maxOffsetY = std::max(0.0, ph - cropH);
    const double sx = maxOffsetX * std::clamp(panX, 0.0, 1.0);
    const double sy = maxOffsetY * std::clamp(panY, 0.0, 1.0);

    // 围绕画面中心做微幅电影云台滚转（并略放大 2.4% 避免露黑边）
    p.translate(width * 0.5, height * 0.5);
    p.rotate(rollDeg);
    const double pad = 1.028;
    const QRectF dstRect(-width * 0.5 * pad, -height * 0.5 * pad, width * pad, height * pad);
    p.drawImage(dstRect, photo, QRectF(sx, sy, cropW, cropH));
    p.restore();
}

// 2.5D 实景物理动态引擎：按景点真实地貌叠加动态飘雪 / 粼粼水波+孔明灯 / 旋转落樱银杏 / 流动云海+丁达尔光柱
void drawScenePhysicsOverlay(QPainter& p, int width, int height,
                             ScenePhysicsKind kind, const std::string& visualStyle,
                             double globalTime) {
    const double kPi = 3.14159265358979323846;
    p.save();

    if (kind == ScenePhysicsKind::Snowfall) {
        // 3 层景深飘雪：远景细雪 + 中景轻盈雪花 + 近景虚化光斑大雪
        p.setPen(Qt::NoPen);
        for (int k = 0; k < 68; ++k) {
            const int layer = (k < 30) ? 0 : ((k < 54) ? 1 : 2);
            const double speedY = (layer == 0) ? 48.0 : ((layer == 1) ? 86.0 : 132.0);
            const double windX = (layer == 0) ? 18.0 : ((layer == 1) ? 34.0 : 54.0);
            const double seed1 = std::fmod(k * 97.31 + 13.7, static_cast<double>(width));
            const double seed2 = std::fmod(k * 53.17 + 7.1, static_cast<double>(height));

            double x = std::fmod(seed1 + globalTime * windX + std::sin(globalTime * 2.1 + k * 0.9) * (12.0 + layer * 8.0),
                                 static_cast<double>(width));
            if (x < 0.0) x += width;
            double y = std::fmod(seed2 + globalTime * speedY, static_cast<double>(height));

            const double radius = (layer == 0) ? 1.5 : ((layer == 1) ? 2.8 : 5.2);
            const int alpha = (layer == 0) ? 145 : ((layer == 1) ? 195 : 130);
            QRadialGradient fl(x, y, radius * 1.9);
            fl.setColorAt(0.0, QColor(255, 255, 255, alpha));
            fl.setColorAt(0.6, QColor(232, 244, 255, alpha / 2));
            fl.setColorAt(1.0, QColor(255, 255, 255, 0));
            p.setBrush(fl);
            p.drawEllipse(QPointF(x, y), radius * 1.9, radius * 1.9);
        }
    } else if (kind == ScenePhysicsKind::WaterRipples) {
        // 下半画幅实时粼粼水波反射高光 + 缓缓升空的暖金色灯火/萤火
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        p.setPen(Qt::NoPen);
        const double waterTop = height * 0.60;
        const double waterH = height * 0.30;
        for (int i = 0; i < 28; ++i) {
            const double depth = static_cast<double>(i) / 27.0;  // 0 远水 -> 1 近水
            const double wy = waterTop + depth * depth * waterH;
            const double shimmer = 0.5 + 0.5 * std::sin(globalTime * 3.8 + i * 1.37);
            const double wx = std::fmod((i * 119.0 + std::sin(globalTime * 1.6 + i) * 28.0) + width,
                                        static_cast<double>(width));
            const double rw = 26.0 + depth * 64.0 + shimmer * 22.0;
            const double rh = 1.6 + depth * 2.4;
            const int a = static_cast<int>((38.0 + 52.0 * shimmer) * (0.45 + 0.55 * depth));
            QLinearGradient rg(wx - rw * 0.5, wy, wx + rw * 0.5, wy);
            rg.setColorAt(0.0, QColor(255, 240, 195, 0));
            rg.setColorAt(0.5, QColor(255, 244, 210, a));
            rg.setColorAt(1.0, QColor(255, 240, 195, 0));
            p.setBrush(rg);
            p.drawRoundedRect(QRectF(wx - rw * 0.5, wy, rw, rh), rh * 0.5, rh * 0.5);
        }
        // 20 盏缓慢升腾的暖金流光微尘/灯火
        for (int k = 0; k < 20; ++k) {
            const double speed = 22.0 + (k % 5) * 9.0;
            double lx = std::fmod(k * 83.7 + std::sin(globalTime * 1.5 + k * 1.3) * 26.0 + width,
                                  static_cast<double>(width));
            double ly = height - std::fmod(k * 41.3 + globalTime * speed, static_cast<double>(height * 0.85));
            const double pulse = 0.55 + 0.45 * std::sin(globalTime * 4.2 + k * 2.1);
            const double rad = (3.2 + (k % 3) * 2.0) * (0.85 + 0.3 * pulse);
            QRadialGradient gl(lx, ly, rad * 2.8);
            gl.setColorAt(0.0, QColor(255, 224, 150, static_cast<int>(165 * pulse)));
            gl.setColorAt(0.45, QColor(251, 146, 60, static_cast<int>(78 * pulse)));
            gl.setColorAt(1.0, QColor(251, 146, 60, 0));
            p.setBrush(gl);
            p.drawEllipse(QPointF(lx, ly), rad * 2.8, rad * 2.8);
        }
    } else if (kind == ScenePhysicsKind::FallingSakura || kind == ScenePhysicsKind::FallingGinkgo) {
        // 3D 翻飞旋转的花瓣（粉白樱花）或秋日金黄银杏叶
        const bool isSakura = (kind == ScenePhysicsKind::FallingSakura);
        p.setPen(Qt::NoPen);
        for (int k = 0; k < 34; ++k) {
            const double depth = 0.55 + (k % 4) * 0.25;
            double x = std::fmod(k * 67.4 + globalTime * (46.0 * depth) + std::sin(globalTime * 2.2 + k) * 24.0,
                                 static_cast<double>(width + 40)) - 20.0;
            double y = std::fmod(k * 43.9 + globalTime * (54.0 * depth), static_cast<double>(height + 30)) - 15.0;
            const double spin = globalTime * (2.6 + (k % 3) * 0.9) + k * 1.1;
            const double flip = 0.32 + 0.68 * std::fabs(std::cos(spin * 0.8));

            p.save();
            p.translate(x, y);
            p.rotate(std::sin(spin) * 58.0 + k * 17.0);
            p.scale(depth * flip, depth);

            QPainterPath petal;
            if (isSakura) {
                petal.moveTo(0, -6);
                petal.cubicTo(6, -3, 5, 5, 0, 7);
                petal.cubicTo(-5, 5, -6, -3, 0, -6);
                p.setBrush(k % 2 == 0 ? QColor(255, 205, 222, 215) : QColor(255, 232, 240, 195));
            } else {
                // 银杏扇形叶
                petal.moveTo(0, 7);
                petal.cubicTo(8, 2, 7, -6, 1.2, -5);
                petal.lineTo(0, -2);
                petal.lineTo(-1.2, -5);
                petal.cubicTo(-7, -6, -8, 2, 0, 7);
                p.setBrush(k % 2 == 0 ? QColor(250, 204, 21, 215) : QColor(245, 158, 11, 195));
            }
            p.drawPath(petal);
            p.restore();
        }
    } else {
        // 流动山巅云海雾带 + 动态呼吸的斜射丁达尔体积光柱 + 浮尘光点
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        p.setPen(Qt::NoPen);

        // 体积丁达尔阳光射线
        const double rayBreath = 0.65 + 0.35 * std::sin(globalTime * 1.4);
        for (int r = 0; r < 3; ++r) {
            const double rx = width * (0.12 + r * 0.22) + std::sin(globalTime * 0.6 + r) * 28.0;
            QPolygonF shaft;
            shaft << QPointF(rx - 22.0, 0.0)
                  << QPointF(rx + 46.0, 0.0)
                  << QPointF(rx + 210.0, height)
                  << QPointF(rx + 85.0, height);
            QLinearGradient lg(rx, 0, rx + 140.0, height * 0.85);
            lg.setColorAt(0.0, QColor(255, 236, 185, static_cast<int>(44 * rayBreath)));
            lg.setColorAt(0.55, QColor(255, 220, 150, static_cast<int>(18 * rayBreath)));
            lg.setColorAt(1.0, QColor(255, 210, 130, 0));
            p.setBrush(lg);
            p.drawPolygon(shaft);
        }

        // 3 条视差流动薄云海雾带
        for (int c = 0; c < 4; ++c) {
            const double speed = 26.0 + c * 14.0;
            const double cx = std::fmod(c * 240.0 + globalTime * speed, static_cast<double>(width + 380)) - 190.0;
            const double cy = height * (0.58 + c * 0.07) + std::sin(globalTime * 0.9 + c) * 8.0;
            QRadialGradient mist(cx, cy, 220.0);
            mist.setColorAt(0.0, QColor(241, 245, 255, 42));
            mist.setColorAt(0.55, QColor(226, 232, 240, 18));
            mist.setColorAt(1.0, QColor(226, 232, 240, 0));
            p.setBrush(mist);
            p.drawEllipse(QPointF(cx, cy), 220.0, 56.0);
        }

        // 22 颗飘荡金色光尘
        for (int k = 0; k < 22; ++k) {
            double mx = std::fmod(k * 71.3 + globalTime * (20.0 + (k % 4) * 9.0), static_cast<double>(width));
            double my = height * 0.14 + std::fmod(k * 43.7 + std::sin(globalTime * 1.9 + k) * 22.0 + height, height * 0.66);
            const double a = 55.0 + 65.0 * (0.5 + 0.5 * std::sin(globalTime * 3.1 + k * 1.7));
            const double rad = 1.8 + (k % 3) * 1.3;
            QRadialGradient dg(mx, my, rad * 2.4);
            dg.setColorAt(0.0, QColor(255, 248, 210, static_cast<int>(a)));
            dg.setColorAt(1.0, QColor(255, 248, 210, 0));
            p.setBrush(dg);
            p.drawEllipse(QPointF(mx, my), rad * 2.4, rad * 2.4);
        }
    }

    // 额外电影风味：赛博风追加细腻霓虹宽银幕光束，新海诚风追加柔和天光泛光
    if (visualStyle.find("赛博") != std::string::npos) {
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        const double sy = height * 0.28 + std::sin(globalTime * 1.5) * 18.0;
        QLinearGradient streak(0, sy, width, sy);
        streak.setColorAt(0.0, QColor(34, 211, 238, 0));
        streak.setColorAt(0.5, QColor(34, 211, 238, 42));
        streak.setColorAt(1.0, QColor(232, 121, 249, 0));
        p.fillRect(QRectF(0, sy - 2.0, width, 4.0), streak);
    } else if (visualStyle.find("动画") != std::string::npos || visualStyle.find("新海诚") != std::string::npos) {
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        const double bx = width * (0.76 + 0.04 * std::sin(globalTime * 0.8));
        QRadialGradient bloom(bx, height * 0.18, width * 0.34);
        bloom.setColorAt(0.0, QColor(255, 244, 214, 46));
        bloom.setColorAt(0.5, QColor(186, 230, 253, 18));
        bloom.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(0, 0, width, height, bloom);
    }

    // 胶片柔暗角（自然压暗四角，聚焦中心景深主体）
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    QRadialGradient vig(width * 0.5, height * 0.5, width * 0.66);
    vig.setColorAt(0.62, QColor(0, 0, 0, 0));
    vig.setColorAt(1.0, QColor(5, 8, 16, 95));
    p.fillRect(0, 0, width, height, vig);

    (void)kPi;
    p.restore();
}

// 电影胶片转场暖金变形光晕（在镜头交叉溶变中段平滑掠过，消除 PPT 切页感）
void drawAnamorphicTransitionFlare(QPainter& p, int width, int height, double blend) {
    const double peak = std::sin(std::clamp(blend, 0.0, 1.0) * 3.14159265);
    if (peak <= 0.02) return;
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Screen);
    const double cx = width * (0.20 + 0.60 * blend);
    QRadialGradient leak(cx, height * 0.45, width * 0.45);
    leak.setColorAt(0.0, QColor(255, 222, 165, static_cast<int>(78 * peak)));
    leak.setColorAt(0.45, QColor(251, 146, 60, static_cast<int>(36 * peak)));
    leak.setColorAt(1.0, QColor(255, 200, 120, 0));
    p.fillRect(0, 0, width, height, leak);

    // 水平宽银幕变形镜头光带
    QLinearGradient streak(0, height * 0.45, width, height * 0.45);
    streak.setColorAt(0.0, QColor(255, 240, 210, 0));
    streak.setColorAt(0.5, QColor(255, 244, 218, static_cast<int>(92 * peak)));
    streak.setColorAt(1.0, QColor(255, 240, 210, 0));
    p.fillRect(QRectF(0, height * 0.45 - 2.0, width, 4.0), streak);
    p.restore();
}

// 提炼精炼单行影院字幕（拒绝多行 PPT 大段文字糊脸）
QString makeCinemaSubtitle(const std::string& narration, const std::string& sceneTitle) {
    QString raw = QString::fromStdString(narration).simplified();
    raw.remove(QStringLiteral("**"));
    if (raw.isEmpty()) raw = QString::fromStdString(sceneTitle);
    // 优先截取第一个完整短句（≤ 34 字）
    const int commaPos = raw.indexOf(QStringLiteral("，"));
    const int periodPos = raw.indexOf(QStringLiteral("。"));
    int cut = raw.size();
    if (periodPos > 6 && periodPos <= 34) {
        cut = periodPos;
    } else if (raw.size() > 34) {
        if (commaPos > 10 && commaPos <= 34) {
            cut = commaPos;
        } else {
            cut = 33;
        }
    }
    QString line = raw.left(cut).trimmed();
    if (line.size() < raw.size() && !line.endsWith(QStringLiteral("。")) &&
        !line.endsWith(QStringLiteral("！")) && !line.endsWith(QStringLiteral("？")) &&
        cut == 33) {
        line += QStringLiteral("…");
    }
    return line;
}

bool isCloudVideoProvider(AigcProvider p) {
    return p == AigcProvider::ZhipuCogVideoX ||
           p == AigcProvider::DashScopeWanxVideo ||
           p == AigcProvider::SiliconFlowWanVideo ||
           p == AigcProvider::VolcengineSeedance;
}

bool isWorkBuddyVideoModel(const QString& modelName) {
    const QString m = modelName.trimmed().toLower();
    return m.contains(QStringLiteral("video")) || m.contains(QStringLiteral("kling"));
}

bool isWorkBuddyImageModel(const QString& modelName) {
    const QString m = modelName.trimmed().toLower();
    return m.contains(QStringLiteral("image")) || m.contains(QStringLiteral("hunyuan-image")) ||
           m.contains(QStringLiteral("hy-image")) || m.contains(QStringLiteral("dall-e"));
}

QString resolveWorkBuddySubUrl(const std::string& rawBase, const QString& suffix) {
    QString base = QString::fromStdString(rawBase).trimmed();
    if (base.isEmpty()) base = LlmClient::loadWorkBuddyBridgeSettings().baseUrl;
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    for (const QString& tail : {QStringLiteral("/chat/completions"),
                                QStringLiteral("/images/generations"),
                                QStringLiteral("/videos/generations"),
                                QStringLiteral("/videos/tasks"),
                                QStringLiteral("/models")}) {
        if (base.endsWith(tail)) {
            base.chop(tail.size());
            break;
        }
    }
    return base + suffix;
}

QString encodePhotoAsDataUri(const QString& path, int maxEdge = 1280) {
    if (path.isEmpty() || !QFile::exists(path)) return QString();
    QImage img(path);
    if (img.isNull()) return QString();
    if (img.width() > maxEdge || img.height() > maxEdge) {
        img = img.scaled(maxEdge, maxEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QByteArray jpegBytes;
    QBuffer buf(&jpegBytes);
    buf.open(QIODevice::WriteOnly);
    if (!img.save(&buf, "JPG", 85) || jpegBytes.isEmpty()) return QString();
    return QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(jpegBytes.toBase64());
}

std::string buildCinematicVideoPrompt(const AigcVideoRequest& req) {
    const std::string enStyle = mapStyleToPrompt(req.visualStyle);
    QString parts;
    if (!req.location.empty()) {
        parts += QString::fromStdString(mapDestinationToEnglish(req.location)) + QStringLiteral(", ");
    }
    const QString cleanDesc = QString::fromStdString(stripMarkdownStars(req.description))
                                  .simplified()
                                  .left(450);
    if (!cleanDesc.isEmpty()) {
        parts += cleanDesc + QStringLiteral(", ");
    }
    parts += QStringLiteral("smooth slow cinematic drone gliding shot, natural fluid motion, ")
             + QString::fromStdString(enStyle);
    return parts.toStdString();
}

QString generateRealVideoViaWorkBuddy(QNetworkAccessManager& mgr,
                                      const LlmEndpointConfig& cfg,
                                      const std::string& prompt,
                                      const QString& refImageDataUri,
                                      const QString& mp4SavePath,
                                      AigcAnimator::ProgressCallback onProgress,
                                      QString* errOut) {
    const WorkBuddyBridgeSettings wb = LlmClient::loadWorkBuddyBridgeSettings();
    const QString token = cfg.apiKey.empty() ? wb.proxyToken : LlmClient::sanitizeApiKey(QString::fromStdString(cfg.apiKey));
    const QString submitUrl = resolveWorkBuddySubUrl(cfg.apiBaseUrl, QStringLiteral("/videos/generations"));
    const QString pollUrl = resolveWorkBuddySubUrl(cfg.apiBaseUrl, QStringLiteral("/videos/tasks"));
    const QString model = cfg.modelName.empty() ? QStringLiteral("kling-video-v3")
                                                : QString::fromStdString(cfg.modelName).trimmed();

    auto makeReq = [&](const QString& url) {
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        if (!token.isEmpty()) {
            req.setRawHeader("Authorization", QByteArray("Bearer ") + token.toUtf8());
        }
        return req;
    };

    QJsonObject body;
    body["model"] = model;
    body["prompt"] = QString::fromStdString(prompt);
    body["seconds"] = 5;
    body["aspect_ratio"] = "16:9";
    if (!refImageDataUri.isEmpty()) {
        body["image_url"] = refImageDataUri;
    }
    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);

    if (onProgress) {
        onProgress(1, 5, QStringLiteral("正在通过本机 WorkBuddy 提交视频任务（%1）...").arg(model));
        QCoreApplication::processEvents();
    }
    int status = 0;
    QByteArray submitResp = httpRequestSync(mgr, makeReq(submitUrl), &payload, 30000, errOut, &status);
    // 若上游暂不支持 image_url 参数并返回 400，自动退回纯文本描述重试一次
    if (submitResp.isEmpty() && status == 400 && !refImageDataUri.isEmpty()) {
        body.remove(QStringLiteral("image_url"));
        payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
        submitResp = httpRequestSync(mgr, makeReq(submitUrl), &payload, 30000, errOut, &status);
    }
    if (submitResp.isEmpty()) {
        if (errOut && status == 0) {
            *errOut = QStringLiteral("无法连接本机 WorkBuddy 接入层（%1），请先启动 node tools/workbuddy_bridge.mjs").arg(submitUrl);
        }
        return QString();
    }
    const QJsonObject submitObj = QJsonDocument::fromJson(submitResp).object();
    const QString taskId = submitObj["id"].toString().trimmed();
    if (taskId.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("WorkBuddy 未返回视频任务 ID：%1").arg(QString::fromUtf8(submitResp.left(260)));
        return QString();
    }

    for (int i = 0; i < 60; ++i) {
        if (onProgress) {
            onProgress(std::min(4, 1 + i / 15), 5,
                       QStringLiteral("WorkBuddy 视频渲染中（%1，已等待 %2s）...").arg(model).arg((i + 1) * 3));
            QCoreApplication::processEvents();
        }
        QEventLoop waitLoop;
        QTimer::singleShot(3000, &waitLoop, &QEventLoop::quit);
        waitLoop.exec();

        QNetworkRequest pollReq{QUrl(pollUrl)};
        pollReq.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        if (!token.isEmpty()) {
            pollReq.setRawHeader("Authorization", QByteArray("Bearer ") + token.toUtf8());
        }
        QJsonObject pollBody;
        pollBody["task_id"] = taskId;
        QByteArray pollPayload = QJsonDocument(pollBody).toJson(QJsonDocument::Compact);
        int pollStatus = 0;
        QByteArray pollResp = httpRequestSync(mgr, pollReq, &pollPayload, 15000, errOut, &pollStatus);
        if (pollResp.isEmpty()) {
            if (pollStatus == 401 || pollStatus == 403 || pollStatus == 404 || pollStatus == 503) {
                return QString();
            }
            continue;
        }
        const QJsonObject obj = QJsonDocument::fromJson(pollResp).object();
        const QString st = obj["status"].toString();
        if (st == QLatin1String("completed")) {
            const QString videoUrl = obj["data"].toArray().first().toObject()["url"].toString();
            if (videoUrl.isEmpty()) {
                if (errOut) *errOut = QStringLiteral("WorkBuddy 视频任务完成但未返回下载地址");
                return QString();
            }
            QNetworkRequest dlReq{QUrl(videoUrl)};
            dlReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            QString dlErr;
            const QByteArray mp4Bytes = httpRequestSync(mgr, dlReq, nullptr, 60000, &dlErr);
            QFile out(mp4SavePath);
            if (mp4Bytes.size() > 10000 && out.open(QIODevice::WriteOnly)) {
                out.write(mp4Bytes);
                return mp4SavePath;
            }
            if (errOut) *errOut = QStringLiteral("下载 WorkBuddy 视频失败：%1").arg(dlErr);
            return QString();
        }
        if (st == QLatin1String("failed")) {
            if (errOut) *errOut = QStringLiteral("WorkBuddy 视频生成失败：%1").arg(QString::fromUtf8(pollResp.left(260)));
            return QString();
        }
    }
    if (errOut) *errOut = QStringLiteral("WorkBuddy 视频任务轮询超时（taskId=%1）").arg(taskId);
    return QString();
}

bool generateFrameViaWorkBuddyImage(QNetworkAccessManager& mgr,
                                    const LlmEndpointConfig& cfg,
                                    const StoryboardFrame& frame,
                                    const QString& cachePath,
                                    QString* errOut) {
    const WorkBuddyBridgeSettings wb = LlmClient::loadWorkBuddyBridgeSettings();
    const QString token = cfg.apiKey.empty() ? wb.proxyToken : LlmClient::sanitizeApiKey(QString::fromStdString(cfg.apiKey));
    const QString url = resolveWorkBuddySubUrl(cfg.apiBaseUrl, QStringLiteral("/images/generations"));
    const QString model = cfg.modelName.empty() ? QStringLiteral("hunyuan-image-alpha")
                                                : QString::fromStdString(cfg.modelName).trimmed();

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!token.isEmpty()) {
        req.setRawHeader("Authorization", QByteArray("Bearer ") + token.toUtf8());
    }
    QJsonObject body;
    body["model"] = model;
    body["prompt"] = QString::fromStdString(frame.imagePrompt);
    body["size"] = "1024x1024";
    body["n"] = 1;
    QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);

    int status = 0;
    const QByteArray resp = httpRequestSync(mgr, req, &payload, 180000, errOut, &status);
    if (resp.isEmpty()) {
        if (errOut && status == 0) {
            *errOut = QStringLiteral("无法连接本机 WorkBuddy 接入层（%1），请先启动 node tools/workbuddy_bridge.mjs").arg(url);
        }
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(resp).object();
    const QJsonArray arr = obj["data"].toArray();
    if (arr.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("WorkBuddy 生图响应缺少 data 字段：%1").arg(QString::fromUtf8(resp.left(260)));
        return false;
    }
    const QJsonObject first = arr.first().toObject();
    if (first.contains("b64_json")) {
        const QByteArray raw = QByteArray::fromBase64(first["b64_json"].toString().toLatin1());
        QFile out(cachePath);
        if (raw.size() > 500 && out.open(QIODevice::WriteOnly)) {
            out.write(raw);
            return true;
        }
    } else if (first.contains("url")) {
        return downloadImageToFile(mgr, first["url"].toString(), cachePath, 30000, errOut);
    }
    if (errOut) *errOut = QStringLiteral("WorkBuddy 生图响应既无 url 也无 b64_json");
    return false;
}

bool enhanceStoryboardViaWorkBuddyChat(const AigcVideoRequest& req,
                                       int validPhotoCount,
                                       const LlmEndpointConfig& cfg,
                                       std::vector<StoryboardFrame>& frames,
                                       QString* usedModelOut,
                                       QString* errOut) {
    const WorkBuddyBridgeSettings wb = LlmClient::loadWorkBuddyBridgeSettings();
    ChatEndpointConfig chatCfg;
    chatCfg.provider = ChatProvider::WorkBuddyLocal;
    chatCfg.apiBaseUrl = cfg.apiBaseUrl.empty() ? wb.baseUrl.toStdString() : cfg.apiBaseUrl;
    chatCfg.modelName = !cfg.modelName.empty()
                            ? cfg.modelName
                            : (!wb.chatModel.isEmpty() ? wb.chatModel.toStdString()
                                                       : LlmClient::defaultModel(ChatProvider::WorkBuddyLocal).toStdString());
    chatCfg.apiKey = cfg.apiKey.empty() ? wb.proxyToken.toStdString() : cfg.apiKey;
    chatCfg.temperature = 0.7;

    const int sceneCount = static_cast<int>(frames.size());
    const QString sysPrompt = QStringLiteral(
        "你是资深微电影分镜导演。请仅输出严格合法的 JSON 数组（共 %1 个元素），"
        "每个元素包含字段 sceneTitle（中文幕标题，≤16字）、narration（中文旁白，≤32字）、"
        "imagePrompt（英文画面提示词，≤40词）。不要输出任何多余解释或 Markdown 代码块。")
                                  .arg(sceneCount);
    const QString userPrompt = QStringLiteral("主题/地点：%1\n标题：%2\n风格：%3\n用户已上传拍摄照片数量：%4 张\n文字描述：%5")
                                   .arg(QString::fromStdString(req.location.empty() ? "自定义创作" : req.location),
                                        QString::fromStdString(req.title.empty() ? "AI 视频创作" : req.title),
                                        QString::fromStdString(req.visualStyle),
                                        QString::number(validPhotoCount),
                                        QString::fromStdString(req.description).left(800));

    const ChatReply reply = LlmClient::chat(chatCfg, sysPrompt, {{"user", userPrompt.toStdString()}});
    if (usedModelOut) *usedModelOut = reply.usedModel;
    if (!reply.ok) {
        if (errOut) {
            if (reply.httpStatus == 0) {
                *errOut = QStringLiteral("无法连接本机 WorkBuddy 接入层（%1），请先启动 node tools/workbuddy_bridge.mjs（%2）")
                              .arg(QString::fromStdString(chatCfg.apiBaseUrl), reply.errorMessage);
            } else {
                *errOut = reply.errorMessage;
            }
        }
        return false;
    }

    QString raw = reply.replyText.trimmed();
    const int startArr = raw.indexOf(QLatin1Char('['));
    const int endArr = raw.lastIndexOf(QLatin1Char(']'));
    if (startArr >= 0 && endArr > startArr) {
        const QJsonDocument doc = QJsonDocument::fromJson(raw.mid(startArr, endArr - startArr + 1).toUtf8());
        if (doc.isArray()) {
            const QJsonArray arr = doc.array();
            for (int i = 0; i < std::min(static_cast<int>(frames.size()), static_cast<int>(arr.size())); ++i) {
                const QJsonObject item = arr.at(i).toObject();
                const QString st = item["sceneTitle"].toString().trimmed();
                const QString nr = item["narration"].toString().trimmed();
                const QString ip = item["imagePrompt"].toString().trimmed();
                if (!st.isEmpty()) frames[static_cast<size_t>(i)].sceneTitle = st.toStdString();
                if (!nr.isEmpty()) frames[static_cast<size_t>(i)].narration = nr.toStdString();
                if (!ip.isEmpty()) frames[static_cast<size_t>(i)].imagePrompt = ip.toStdString();
                frames[static_cast<size_t>(i)].generatedByAi = true;
            }
            return true;
        }
    }

    // 若模型未按 JSON 格式返回，安全按句拆分填回旁白，避免报错崩溃
    const auto fallbackSentences = splitSentences(raw.toStdString());
    for (int i = 0; i < std::min(static_cast<int>(frames.size()), static_cast<int>(fallbackSentences.size())); ++i) {
        frames[static_cast<size_t>(i)].narration = fallbackSentences[static_cast<size_t>(i)];
        frames[static_cast<size_t>(i)].generatedByAi = true;
    }
    return true;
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
        cfg.provider = AigcProvider::DashScopeWanxVideo;
        cfg.apiKey = k2;
        cfg.modelName = "wanx2.1-t2v-turbo";
    } else if (const char* k3 = std::getenv("SILICONFLOW_API_KEY"); k3 && k3[0] != '\0') {
        cfg.provider = AigcProvider::SiliconFlowWanVideo;
        cfg.apiKey = k3;
        cfg.modelName = "Wan-AI/Wan2.1-T2V-14B-Turbo";
    } else if (const char* k4 = std::getenv("OPENAI_API_KEY"); k4 && k4[0] != '\0') {
        cfg.provider = AigcProvider::OpenAICompatible;
        cfg.apiKey = k4;
        cfg.modelName = "dall-e-3";
        if (const char* bo = std::getenv("OPENAI_BASE_URL"); bo && bo[0] != '\0') cfg.apiBaseUrl = bo;
    } else if (const char* kwb = std::getenv("WORKBUDDY_BRIDGE_URL"); kwb && kwb[0] != '\0') {
        const WorkBuddyBridgeSettings wb = LlmClient::loadWorkBuddyBridgeSettings();
        cfg.provider = AigcProvider::WorkBuddyLocal;
        cfg.apiBaseUrl = wb.baseUrl.toStdString();
        cfg.modelName = wb.aigcModel.isEmpty() ? "deepseek-v4.1-flash" : wb.aigcModel.toStdString();
        cfg.apiKey = wb.proxyToken.toStdString();
    }

    QFile f("config/secrets.json");
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        const QString prov = obj["provider"].toString().toLower();
        if (prov.contains("workbuddy")) {
            const WorkBuddyBridgeSettings wb = LlmClient::loadWorkBuddyBridgeSettings();
            cfg.provider = AigcProvider::WorkBuddyLocal;
            cfg.apiBaseUrl = obj["api_base_url"].toString().trimmed().isEmpty()
                                 ? wb.baseUrl.toStdString()
                                 : obj["api_base_url"].toString().trimmed().toStdString();
            if (obj.contains("image_model") && !obj["image_model"].toString().isEmpty()) {
                cfg.modelName = obj["image_model"].toString().toStdString();
            } else if (obj.contains("model") && !obj["model"].toString().isEmpty()) {
                cfg.modelName = obj["model"].toString().toStdString();
            } else if (!wb.aigcModel.isEmpty()) {
                cfg.modelName = wb.aigcModel.toStdString();
            } else {
                cfg.modelName = "deepseek-v4.1-flash";
            }
            cfg.apiKey = obj["api_key"].toString().isEmpty() ? wb.proxyToken.toStdString()
                                                             : obj["api_key"].toString().toStdString();
        } else if (obj.contains("api_key") && !obj["api_key"].toString().isEmpty()) {
            cfg.apiKey = obj["api_key"].toString().toStdString();
            if (obj.contains("api_base_url")) cfg.apiBaseUrl = obj["api_base_url"].toString().toStdString();
            if (obj.contains("image_model") && !obj["image_model"].toString().isEmpty()) {
                cfg.modelName = obj["image_model"].toString().toStdString();
            } else if (obj.contains("model") && !obj["model"].toString().isEmpty()) {
                cfg.modelName = obj["model"].toString().toStdString();
            }
            if (prov.contains("gemini") || prov.contains("google")) cfg.provider = AigcProvider::GeminiNativeImage;
            else if (prov.contains("zhipu")) cfg.provider = AigcProvider::ZhipuCogVideoX;
            else if (prov.contains("wanx") || prov.contains("dashscope")) cfg.provider = AigcProvider::DashScopeWanxVideo;
            else if (prov.contains("silicon")) cfg.provider = AigcProvider::SiliconFlowWanVideo;
            else if (prov.contains("doubao") || prov.contains("volc")) cfg.provider = AigcProvider::VolcengineSeedance;
            else cfg.provider = AigcProvider::OpenAICompatible;
        }
    }
    return cfg;
}

AigcAnimationResult AigcAnimator::generateAiAnimation(const DiaryEntry& diary,
                                                      const std::string& visualStyle,
                                                      const LlmEndpointConfig& config,
                                                      ProgressCallback onProgress) {
    AigcVideoRequest req;
    req.title = diary.title;
    req.location = diary.destination;
    req.description = diary.content;
    req.photoPaths = diary.imagePaths;
    req.visualStyle = visualStyle;
    return generateFromRequest(req, config, std::move(onProgress));
}

AigcAnimationResult AigcAnimator::generateFromRequest(const AigcVideoRequest& req,
                                                      const LlmEndpointConfig& config,
                                                      ProgressCallback onProgress) {
    AigcAnimationResult res;
    const std::string displayLabel = !req.location.empty()
                                         ? req.location
                                         : (!req.title.empty() ? req.title : "AI 创意短片");
    const std::string visualStyle = req.visualStyle.empty() ? "电影胶片写实风" : req.visualStyle;
    res.overallTheme = displayLabel + " · " + visualStyle;

    // 仅保留本地真实存在且可读的照片
    std::vector<std::string> validPhotos;
    for (const auto& p : req.photoPaths) {
        const QString qp = QString::fromStdString(p).trimmed();
        if (!qp.isEmpty() && QFile::exists(qp)) {
            validPhotos.push_back(qp.toStdString());
        }
    }
    const int validPhotoCount = static_cast<int>(validPhotos.size());
    const int frameCount = std::max(4, std::min(validPhotoCount > 0 ? validPhotoCount : 4, 8));

    const std::string enScene = !req.location.empty()
                                    ? mapDestinationToEnglish(req.location)
                                    : std::string("cinematic travel photography scene");
    const std::string enStyle = mapStyleToPrompt(visualStyle);
    const std::string descSnippet = QString::fromStdString(stripMarkdownStars(req.description))
                                        .simplified()
                                        .left(260)
                                        .toStdString();
    auto sentences = splitSentences(req.description);
    if (sentences.empty()) {
        sentences.push_back("用镜头与光线定格" + displayLabel + "的动人瞬间。");
    }

    struct SceneBlueprint {
        const char* titlePrefix;
        const char* cameraPrompt;
    };
    static const SceneBlueprint kBlueprints[4] = {
        {"第一幕 · 序曲初见", "wide establishing shot at soft golden light, serene atmosphere"},
        {"第二幕 · 焦点特写", "eye-level iconic detail close-up, crystal clear textures, sunlit depth"},
        {"第三幕 · 漫步流光", "cinematic moving perspective through scenic surroundings, warm film tones"},
        {"第四幕 · 余韵收尾", "breathtaking twilight sky finale, glowing warm reflections, poetic mood"},
    };

    for (int i = 0; i < frameCount; ++i) {
        StoryboardFrame f;
        f.index = i;
        if (i < 4) {
            f.sceneTitle = std::string(kBlueprints[i].titlePrefix) + " · " + displayLabel;
        } else {
            f.sceneTitle = "第 " + std::to_string(i + 1) + " 幕 · " + displayLabel;
        }
        f.narration = (i < static_cast<int>(sentences.size()))
                          ? sentences[static_cast<size_t>(i)]
                          : (!req.title.empty() ? req.title : sentences[static_cast<size_t>(i) % sentences.size()]);
        const std::string basePrompt = !descSnippet.empty() ? (enScene + ", " + descSnippet) : enScene;
        f.imagePrompt = basePrompt + ", " + kBlueprints[i % 4].cameraPrompt + ", " + enStyle;
        if (i < validPhotoCount) {
            f.imagePath = validPhotos[static_cast<size_t>(i)];
        }
        f.durationMs = 3800;
        res.frames.push_back(std::move(f));
    }

    QDir().mkpath(QStringLiteral("cache/aigc"));
    QDir().mkpath(QStringLiteral("aigc_output"));
    QNetworkAccessManager mgr;

    const qint64 stampMs = QDateTime::currentMSecsSinceEpoch();
    const std::string videoPrompt = buildCinematicVideoPrompt(req);
    const QString refImageDataUri = (validPhotoCount > 0)
                                        ? encodePhotoAsDataUri(QString::fromStdString(validPhotos.front()))
                                        : QString();

    // 辅助函数：若用户上传了 1~3 张照片，基于实拍图派生缺失分镜的电影构图景别，确保每一幕都有实景画面
    auto fillMissingFramesFromUserPhotos = [&]() {
        if (validPhotoCount <= 0) return;
        for (int i = 0; i < static_cast<int>(res.frames.size()); ++i) {
            auto& frame = res.frames[static_cast<size_t>(i)];
            if (!frame.imagePath.empty() && QFile::exists(QString::fromStdString(frame.imagePath))) continue;
            const std::string& srcPath = validPhotos[static_cast<size_t>(i % validPhotoCount)];
            QImage srcImg(QString::fromStdString(srcPath));
            if (srcImg.isNull()) continue;
            const QByteArray hash = QCryptographicHash::hash(
                                        QByteArray::fromStdString(srcPath + "|shot|" + std::to_string(i)),
                                        QCryptographicHash::Md5)
                                        .toHex()
                                        .left(10);
            const QString derivedPath = QStringLiteral("cache/aigc/user_shot_%1_%2.jpg")
                                            .arg(QString::fromLatin1(hash))
                                            .arg(i);
            if (synthesizeCinematicAiShot(srcImg, i, derivedPath)) {
                frame.imagePath = derivedPath.toStdString();
            }
        }
    };

    // 分支 0：本机 WorkBuddy 反向代理接入层（失败时直接返回可读错误，绝不静默降级吞错）
    if (config.provider == AigcProvider::WorkBuddyLocal) {
        const WorkBuddyBridgeSettings wb = LlmClient::loadWorkBuddyBridgeSettings();
        const QString wbBase = config.apiBaseUrl.empty()
                                   ? wb.baseUrl
                                   : QString::fromStdString(config.apiBaseUrl).trimmed();
        if (onProgress) {
            onProgress(0, frameCount, QStringLiteral("正在连接本机 WorkBuddy 接入层（未启动时自动后台拉起）..."));
            QCoreApplication::processEvents();
        }
        QString bridgeErr;
        if (!LlmClient::ensureWorkBuddyBridgeRunning(wbBase, &bridgeErr)) {
            res.errorMessage = bridgeErr.toStdString();
            res.providerSummary = "本机 WorkBuddy 接入层启动失败[" + extractConciseApiError(res.errorMessage).toStdString() + "]";
            return res;
        }
        const QString model = QString::fromStdString(config.modelName).trimmed();
        if (isWorkBuddyVideoModel(model)) {
            QString err;
            const QString mp4Path = QStringLiteral("aigc_output/workbuddy_video_%1.mp4").arg(stampMs);
            const QString savedMp4 =
                generateRealVideoViaWorkBuddy(mgr, config, videoPrompt, refImageDataUri, mp4Path, onProgress, &err);
            if (!savedMp4.isEmpty()) {
                res.usedRemoteAi = true;
                res.hasRealVideo = true;
                res.exportedVideoPath = savedMp4.toStdString();
                res.providerSummary = (validPhotoCount > 0 ? "图生视频 · " : "文生视频 · ") +
                                      std::string("WorkBuddy（") + model.toStdString() + "）生成成功";
                return res;
            }
            res.errorMessage = err.toStdString();
            res.providerSummary = "本机 WorkBuddy 调用失败[" + extractConciseApiError(res.errorMessage).toStdString() + "]";
            return res;
        }
        if (isWorkBuddyImageModel(model)) {
            int okCount = 0;
            QImage firstArt;
            for (int i = 0; i < static_cast<int>(res.frames.size()); ++i) {
                auto& frame = res.frames[static_cast<size_t>(i)];
                if (!frame.imagePath.empty() && QFile::exists(QString::fromStdString(frame.imagePath))) {
                    if (firstArt.isNull()) firstArt.load(QString::fromStdString(frame.imagePath));
                    ++okCount;
                    continue;
                }
                if (onProgress) {
                    onProgress(i + 1, static_cast<int>(res.frames.size()),
                               QStringLiteral("正在通过本机 WorkBuddy 绘制第 %1/%2 幕（%3）...")
                                   .arg(i + 1)
                                   .arg(res.frames.size())
                                   .arg(model));
                    QCoreApplication::processEvents();
                }
                const QByteArray hash = QCryptographicHash::hash(
                                            QByteArray::fromStdString(frame.imagePrompt + "|wb|" + config.modelName),
                                            QCryptographicHash::Md5)
                                            .toHex()
                                            .left(12);
                const QString cachePath = QStringLiteral("cache/aigc/wb_%1.jpg").arg(QString::fromLatin1(hash));
                QString err;
                if (generateFrameViaWorkBuddyImage(mgr, config, frame, cachePath, &err)) {
                    frame.imagePath = cachePath.toStdString();
                    frame.generatedByAi = true;
                    if (firstArt.isNull()) firstArt.load(cachePath);
                    ++okCount;
                } else if (!firstArt.isNull()) {
                    const QString derivedPath =
                        QStringLiteral("cache/aigc/wb_derived_%1_%2.jpg").arg(QString::fromLatin1(hash)).arg(i);
                    if (synthesizeCinematicAiShot(firstArt, i, derivedPath)) {
                        frame.imagePath = derivedPath.toStdString();
                        frame.generatedByAi = true;
                        ++okCount;
                    }
                } else {
                    res.errorMessage = err.toStdString();
                    res.providerSummary = "本机 WorkBuddy 生图失败[" + extractConciseApiError(res.errorMessage).toStdString() + "]";
                    return res;
                }
            }
            res.usedRemoteAi = (okCount > 0);
            res.providerSummary = "本机 WorkBuddy 图像模型（" + model.toStdString() + "）+ 30fps 2.5D 电影（" +
                                  std::to_string(okCount) + "/" + std::to_string(frameCount) + " 幕）";
            return res;
        }
        // 对话分镜模型（或未知模型名）：经统一 LlmClient::chat() 转发到本机 WorkBuddy 反代
        if (onProgress) {
            onProgress(1, 2, QStringLiteral("正在通过本机 WorkBuddy 生成 AI 分镜脚本（%1）...")
                                 .arg(model.isEmpty() ? QStringLiteral("默认") : model));
            QCoreApplication::processEvents();
        }
        QString usedModel;
        QString err;
        if (!enhanceStoryboardViaWorkBuddyChat(req, validPhotoCount, config, res.frames, &usedModel, &err)) {
            res.errorMessage = err.toStdString();
            res.providerSummary = "本机 WorkBuddy 调用失败[" + extractConciseApiError(res.errorMessage).toStdString() + "]";
            return res;
        }
        fillMissingFramesFromUserPhotos();
        res.usedRemoteAi = true;
        res.providerSummary = "WorkBuddy AI 分镜（" + usedModel.toStdString() + "）+ " +
                              (validPhotoCount > 0 ? ("实拍素材(" + std::to_string(validPhotoCount) + "张) ") : "") +
                              "2.5D 电影";
        if (onProgress) {
            onProgress(2, 2, QStringLiteral("AI 分镜脚本生成完成（%1）").arg(usedModel));
            QCoreApplication::processEvents();
        }
        return res;
    }

    // 分支 A：4 大真实云端 AI 文生/图生视频引擎（智谱 CogVideoX / 通义万相 Wanx 2.1 / 硅基流动 Wan2.1 / 豆包 Seedance）
    if (isCloudVideoProvider(config.provider) && !config.apiKey.empty()) {
        QString err;
        QString savedMp4;
        std::string engineLabel;
        if (config.provider == AigcProvider::ZhipuCogVideoX) {
            const QString mp4Path = QStringLiteral("aigc_output/cogvideox_%1.mp4").arg(stampMs);
            savedMp4 = generateRealVideoViaZhipuCogVideoX(mgr, config, videoPrompt, refImageDataUri, mp4Path, onProgress, &err);
            engineLabel = "智谱 CogVideoX 真实 AI 视频";
        } else if (config.provider == AigcProvider::DashScopeWanxVideo) {
            const QString mp4Path = QStringLiteral("aigc_output/wanx_video_%1.mp4").arg(stampMs);
            savedMp4 = generateRealVideoViaDashScopeWanx(mgr, config, videoPrompt, refImageDataUri, mp4Path, onProgress, &err);
            engineLabel = "通义万相 Wanx 2.1 真实 AI 视频";
        } else if (config.provider == AigcProvider::SiliconFlowWanVideo) {
            const QString mp4Path = QStringLiteral("aigc_output/siliconflow_wan_%1.mp4").arg(stampMs);
            savedMp4 = generateRealVideoViaSiliconFlowWan(mgr, config, videoPrompt, refImageDataUri, mp4Path, onProgress, &err);
            engineLabel = "硅基流动 Wan2.1 真实 AI 视频";
        } else if (config.provider == AigcProvider::VolcengineSeedance) {
            const QString mp4Path = QStringLiteral("aigc_output/seedance_%1.mp4").arg(stampMs);
            savedMp4 = generateRealVideoViaVolcengineSeedance(mgr, config, videoPrompt, refImageDataUri, mp4Path, onProgress, &err);
            engineLabel = "豆包 Seedance 真实 AI 视频";
        }
        if (!savedMp4.isEmpty()) {
            res.usedRemoteAi = true;
            res.hasRealVideo = true;
            res.exportedVideoPath = savedMp4.toStdString();
            res.providerSummary = (validPhotoCount > 0 ? "图生视频 · " : "文生视频 · ") + engineLabel;
            return res;
        }
        res.errorMessage = err.toStdString();
    }

    // 分支 B：真实 AI 视觉关键帧 + 30fps 2.5D 实景物理动效电影合成
    // （若云端真视频引擎刚因鉴权/网络失败，直接走下方智能降级逻辑并保留精准错误诊断，避免误走无诊断分支）
    int aiSuccessCount = 0;
    bool pollinationsRateLimited = false;
    QImage masterAiImage;

    if (!isCloudVideoProvider(config.provider) || config.apiKey.empty()) {
    for (int i = 0; i < static_cast<int>(res.frames.size()); ++i) {
        auto& frame = res.frames[static_cast<size_t>(i)];
        if (onProgress) {
            onProgress(i + 1, static_cast<int>(res.frames.size()),
                       QStringLiteral("正在调用 AI 视觉模型绘制第 %1/%2 幕高清电影画面...")
                           .arg(i + 1).arg(res.frames.size()));
            QCoreApplication::processEvents();
        }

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
            const QString derivedPath =
                QStringLiteral("cache/aigc/derived_%1_%2.jpg").arg(QString::fromLatin1(hash)).arg(i);
            if (synthesizeCinematicAiShot(masterAiImage, i, derivedPath)) {
                frame.imagePath = derivedPath.toStdString();
                frame.generatedByAi = true;
                ++aiSuccessCount;
            }
        } else if (!err.isEmpty() && res.errorMessage.empty()) {
            res.errorMessage = err.toStdString();
            if (err.contains(QStringLiteral("HTTP 400")) || err.contains(QStringLiteral("HTTP 401")) ||
                err.contains(QStringLiteral("HTTP 403")) || err.contains(QStringLiteral("HTTP 404")) ||
                err.contains(QStringLiteral("HTTP 429")) || err.contains(QStringLiteral("RESOURCE_EXHAUSTED"))) {
                break;
            }
        }
    }
    }

    // 智能降级：若云端生图/生视频接口因配额（如 Gemini 免费档 HTTP 429 limit: 0）失败且未产出实图，
    // 自动切至免 Key 实时扩散引擎（优先复用本地高清实图缓存），确保用户仍可立即观看完整 AI 实景物理电影！
    bool usedAutoFallback = false;
    if (!res.hasRealVideo && aiSuccessCount == 0 && config.provider != AigcProvider::PollinationsFreeAI) {
        LlmEndpointConfig freeCfg;
        freeCfg.provider = AigcProvider::PollinationsFreeAI;
        bool freeRateLimited = false;
        for (int i = 0; i < static_cast<int>(res.frames.size()); ++i) {
            auto& frame = res.frames[static_cast<size_t>(i)];
            if (onProgress) {
                onProgress(i + 1, static_cast<int>(res.frames.size()),
                           QStringLiteral("原接口配额受限，已自动切至免Key AI实景引擎绘制第 %1/%2 幕...")
                               .arg(i + 1).arg(res.frames.size()));
                QCoreApplication::processEvents();
            }
            const QByteArray hash = QCryptographicHash::hash(
                QByteArray::fromStdString(frame.imagePrompt + "|v2|0"),
                QCryptographicHash::Md5).toHex().left(12);
            const QString cachePath = QStringLiteral("cache/aigc/scene_%1.jpg").arg(QString::fromLatin1(hash));
            QString fbErr;
            bool ok = false;
            if (QFile::exists(cachePath)) {
                ok = !QImage(cachePath).isNull();
            } else if (!freeRateLimited) {
                ok = generateFrameViaPollinations(mgr, freeCfg, frame, cachePath, &fbErr);
                if (!ok && (fbErr.contains(QStringLiteral("402")) || fbErr.contains(QStringLiteral("FREE_LIMIT")) ||
                            fbErr.contains(QStringLiteral("429")))) {
                    freeRateLimited = true;
                }
            }
            if (ok) {
                frame.imagePath = cachePath.toStdString();
                frame.generatedByAi = true;
                if (masterAiImage.isNull()) masterAiImage.load(cachePath);
                ++aiSuccessCount;
            } else if (!masterAiImage.isNull()) {
                const QString derivedPath =
                    QStringLiteral("cache/aigc/derived_%1_%2.jpg").arg(QString::fromLatin1(hash)).arg(i);
                if (synthesizeCinematicAiShot(masterAiImage, i, derivedPath)) {
                    frame.imagePath = derivedPath.toStdString();
                    frame.generatedByAi = true;
                    ++aiSuccessCount;
                }
            }
        }
        if (aiSuccessCount > 0) {
            usedAutoFallback = true;
        }
    }

    if (!res.hasRealVideo && validPhotoCount > 0 && aiSuccessCount < frameCount) {
        fillMissingFramesFromUserPhotos();
        aiSuccessCount = frameCount;
    }

    if (!res.hasRealVideo) {
        if (aiSuccessCount > 0) {
            res.usedRemoteAi = true;
            if (usedAutoFallback) {
                const QString concise = extractConciseApiError(res.errorMessage);
                res.providerSummary =
                    ("云端返回[" + concise.toStdString() + "]，已自动切至免Key AI实景 + 30fps 2.5D物理电影（" +
                     std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕实图）");
            } else if (config.provider == AigcProvider::GeminiNativeImage && !config.apiKey.empty()) {
                res.providerSummary = "Google Gemini 原生AI画面 + 30fps 2.5D 电影（" +
                                      std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            } else if (config.provider == AigcProvider::ZhipuCogView && !config.apiKey.empty()) {
                res.providerSummary = "智谱 CogView AI画面 + 30fps 2.5D 电影（" + std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            } else if (config.provider == AigcProvider::VolcengineSeedream && !config.apiKey.empty()) {
                res.providerSummary = "字节豆包 Seedream AI画面 + 30fps 2.5D 电影（" + std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            } else if (config.provider == AigcProvider::SiliconFlowFlux && !config.apiKey.empty()) {
                res.providerSummary = "硅基流动 FLUX AI画面 + 30fps 2.5D 电影（" + std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            } else if (config.provider == AigcProvider::DashScopeWanx && !config.apiKey.empty()) {
                res.providerSummary = "阿里云通义万相 Wanx + 30fps 2.5D 电影（" + std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            } else if (config.provider == AigcProvider::OpenAICompatible && !config.apiKey.empty()) {
                res.providerSummary = "OpenAI 兼容生图 + 30fps 2.5D 电影（" + std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            } else if (validPhotoCount > 0) {
                res.providerSummary = "实拍照片素材(" + std::to_string(validPhotoCount) + "张) + 30fps 2.5D 电影（" +
                                      std::to_string(frameCount) + " 幕）";
            } else {
                res.providerSummary = "Pollinations 实时AI扩散 + 30fps 2.5D 电影（" +
                                      std::to_string(aiSuccessCount) + "/" + std::to_string(frameCount) + " 幕）";
            }
        } else if (!res.errorMessage.empty()) {
            res.providerSummary = "云端返回[" + extractConciseApiError(res.errorMessage).toStdString() + "]";
        } else {
            res.providerSummary = "免 Key AI 处于 45 秒冷却或网络超时（可上传实拍照片或切换 WorkBuddy / 智谱引擎）";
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
    canvas.fill(QColor(5, 8, 16));

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QImage& curImg = loadCachedFrameImage(currentFrame.imagePath);
    const QImage& nxtImg = nextFrame ? loadCachedFrameImage(nextFrame->imagePath) : loadCachedFrameImage(std::string());
    const double globalTime = static_cast<double>(currentFrame.index) * 3.8 + progress * 3.8;

    // 1. 电影画幅主画面：30fps 子像素平滑无人机运镜 + 28% 无缝胶片光晕溶变转场
    const bool hasPhoto = !curImg.isNull();
    if (hasPhoto) {
        drawDroneCinemaShot(p, curImg, width, height, currentFrame.index, progress, globalTime, 1.0);
        if (progress > 0.72 && !nxtImg.isNull()) {
            const double blend = smoothstep((progress - 0.72) / 0.28);
            drawDroneCinemaShot(p, nxtImg, width, height, nextFrame->index, blend * 0.14, globalTime, blend);
            drawAnamorphicTransitionFlare(p, width, height, blend);
        }
    } else {
        QLinearGradient grad(0, 0, width, height);
        const int hueShift = (currentFrame.index * 36) % 360;
        grad.setColorAt(0.0, QColor::fromHsl((205 + hueShift) % 360, 145, 36));
        grad.setColorAt(0.6, QColor::fromHsl((230 + hueShift) % 360, 125, 58));
        grad.setColorAt(1.0, QColor::fromHsl((34 + hueShift) % 360, 165, 88));
        p.fillRect(0, 0, width, height, grad);
    }

    // 2. 目的地专属 2.5D 实景动态天气物理层（飘雪 / 水波灯火 / 翻飞樱花银杏 / 流动云海与丁达尔体积光）
    const ScenePhysicsKind physicsKind = detectScenePhysics(destination);
    drawScenePhysicsOverlay(p, width, height, physicsKind, visualStyle, globalTime);

    // 3. 2.35:1 电影宽银幕上下哑光黑边（彻底摒弃 PPT 风格大块文字压画面）
    const int topBarH = std::max(26, static_cast<int>(height * 0.075));
    const int botBarH = std::max(44, static_cast<int>(height * 0.118));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(5, 8, 16));
    p.drawRect(0, 0, width, topBarH);
    p.drawRect(0, height - botBarH, width, botBarH);

    // 顶栏极简影院元信息（低对比度质感，不抢画面视觉）
    const QString metaTxt = QString::fromStdString("✦ " + destination + " · " + visualStyle);
    p.setPen(QColor(148, 163, 184, 210));
    p.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 8, QFont::DemiBold));
    p.drawText(QRect(16, 0, width - 160, topBarH), Qt::AlignVCenter | Qt::AlignLeft, metaTxt);

    // 顶栏右侧：极简胶片分镜段条（类似 Instagram/电影剪辑轨）
    const int segW = 24;
    const int segGap = 6;
    const int totalSegW = totalFrames * segW + std::max(0, totalFrames - 1) * segGap;
    const int segStartX = width - 16 - totalSegW;
    const int segY = (topBarH - 3) / 2;
    for (int i = 0; i < totalFrames; ++i) {
        const int sx = segStartX + i * (segW + segGap);
        p.setBrush(QColor(255, 255, 255, 45));
        p.drawRoundedRect(QRectF(sx, segY, segW, 3.0), 1.5, 1.5);
        if (i < currentFrame.index) {
            p.setBrush(QColor(56, 189, 248, 220));
            p.drawRoundedRect(QRectF(sx, segY, segW, 3.0), 1.5, 1.5);
        } else if (i == currentFrame.index) {
            p.setBrush(QColor(56, 189, 248));
            p.drawRoundedRect(QRectF(sx, segY, segW * std::clamp(progress, 0.0, 1.0), 3.0), 1.5, 1.5);
        }
    }

    // 4. 底栏居中单行电影字幕（丝滑淡入淡出，纯净电影观感）
    const double textFade = (progress < 0.10) ? (progress / 0.10)
                            : ((progress > 0.88) ? ((1.0 - progress) / 0.12) : 1.0);
    const int alpha = static_cast<int>(std::clamp(textFade, 0.0, 1.0) * 245.0);
    const QString subtitle = makeCinemaSubtitle(currentFrame.narration, currentFrame.sceneTitle);
    p.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 11, QFont::Medium));
    p.setPen(QColor(241, 245, 249, alpha));
    p.drawText(QRect(24, height - botBarH, width - 48, botBarH - 4),
               Qt::AlignCenter | Qt::TextSingleLine, subtitle);

    // 底边 2px 流光时间轴
    const double totalProg = (static_cast<double>(currentFrame.index) + progress) / std::max(1, totalFrames);
    QLinearGradient barGrad(0, 0, width, 0);
    barGrad.setColorAt(0.0, QColor(56, 189, 248));
    barGrad.setColorAt(1.0, QColor(167, 139, 250));
    p.setBrush(QColor(255, 255, 255, 24));
    p.drawRect(0, height - 2, width, 2);
    p.setBrush(barGrad);
    p.drawRect(0, height - 2, static_cast<int>(width * std::clamp(totalProg, 0.0, 1.0)), 2);

    p.end();
    return canvas;
}

std::string AigcAnimator::exportAnimationToFile(const AigcAnimationResult& result,
                                                const std::string& label,
                                                const std::string& visualStyle,
                                                const std::string& targetFilePath,
                                                ProgressCallback onProgress) {
    const QString qTarget = QString::fromStdString(targetFilePath).trimmed();
    if (qTarget.isEmpty()) return "";
    const QFileInfo targetInfo(qTarget);
    if (!targetInfo.dir().mkpath(QStringLiteral("."))) {
        return "";
    }

    if (result.hasRealVideo && !result.exportedVideoPath.empty() &&
        QFile::exists(QString::fromStdString(result.exportedVideoPath))) {
        const QString src = QString::fromStdString(result.exportedVideoPath);
        if (QFileInfo(src).absoluteFilePath() == targetInfo.absoluteFilePath()) {
            return targetInfo.absoluteFilePath().toStdString();
        }
        if (QFile::exists(qTarget)) QFile::remove(qTarget);
        if (QFile::copy(src, qTarget)) {
            return targetInfo.absoluteFilePath().toStdString();
        }
        return "";
    }

    if (result.frames.empty()) return "";

    const QString tmpDir = QStringLiteral("aigc_output/_tmp_export_%1").arg(QDateTime::currentMSecsSinceEpoch());
    if (!QDir().mkpath(tmpDir)) return "";

    int imgIdx = 0;
    const int n = static_cast<int>(result.frames.size());
    const int stepsPerScene = 48;  // 24fps × 2秒/幕
    const int totalSteps = n * stepsPerScene;
    std::vector<QByteArray> mjpegFrames;
    mjpegFrames.reserve(static_cast<size_t>(totalSteps));

    for (int i = 0; i < n; ++i) {
        const auto& cur = result.frames[static_cast<size_t>(i)];
        const auto* nxt = (n > 1) ? &result.frames[static_cast<size_t>((i + 1) % n)] : nullptr;
        for (int step = 0; step < stepsPerScene; ++step) {
            double prog = static_cast<double>(step) / static_cast<double>(stepsPerScene - 1);
            QImage img = renderAnimatedFrame(cur, nxt, label, visualStyle, prog, n, 960, 540);
            QString fname = QString("%1/frame_%2.png").arg(tmpDir).arg(imgIdx++, 4, 10, QChar('0'));
            img.save(fname);
            QByteArray jpgBytes;
            QBuffer buf(&jpgBytes);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "JPG", 90);
            mjpegFrames.push_back(std::move(jpgBytes));
            if (onProgress && (imgIdx % 12 == 0 || imgIdx == totalSteps)) {
                onProgress(imgIdx, totalSteps, QStringLiteral("正在渲染视频帧 %1/%2...").arg(imgIdx).arg(totalSteps));
                QCoreApplication::processEvents();
            }
        }
    }

    std::string finalPath;
    if (!qTarget.endsWith(QStringLiteral(".avi"), Qt::CaseInsensitive)) {
        const QString mp4Path = qTarget.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive)
                                    ? qTarget
                                    : (qTarget + QStringLiteral(".mp4"));
        if (onProgress) {
            onProgress(totalSteps, totalSteps, QStringLiteral("正在使用 FFmpeg 封装 H.264 MP4..."));
            QCoreApplication::processEvents();
        }
        QProcess proc;
        proc.start(QStringLiteral("ffmpeg"),
                   {QStringLiteral("-y"), QStringLiteral("-framerate"), QStringLiteral("24"),
                    QStringLiteral("-i"), tmpDir + QStringLiteral("/frame_%04d.png"),
                    QStringLiteral("-c:v"), QStringLiteral("libx264"),
                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                    QStringLiteral("-movflags"), QStringLiteral("+faststart"),
                    mp4Path});
        if (proc.waitForFinished(45000) && proc.exitCode() == 0 && QFile::exists(mp4Path)) {
            finalPath = QFileInfo(mp4Path).absoluteFilePath().toStdString();
        }
    }

    if (finalPath.empty()) {
        QString aviPath = qTarget;
        if (aviPath.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive)) {
            aviPath.chop(4);
            aviPath += QStringLiteral(".avi");
        } else if (!aviPath.endsWith(QStringLiteral(".avi"), Qt::CaseInsensitive)) {
            aviPath += QStringLiteral(".avi");
        }
        if (writeMjpegAvi(aviPath, mjpegFrames, 960, 540, 24)) {
            finalPath = QFileInfo(aviPath).absoluteFilePath().toStdString();
        }
    }

    QDir(tmpDir).removeRecursively();
    return finalPath;
}

std::string AigcAnimator::exportAnimation(const AigcAnimationResult& result,
                                          const std::string& destination,
                                          const std::string& visualStyle,
                                          const std::string& outputDir) {
    if (result.hasRealVideo && !result.exportedVideoPath.empty() &&
        QFile::exists(QString::fromStdString(result.exportedVideoPath))) {
        return result.exportedVideoPath;
    }
    const QString target = QString::fromStdString(outputDir) + QStringLiteral("/travel_ai_animation.mp4");
    return exportAnimationToFile(result, destination, visualStyle, target.toStdString());
}

}  // namespace travel::aigc
