#include "aigc/aigc_animator.h"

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
#include <QTimer>
#include <QUrl>
#include <cmath>
#include <cstdlib>

namespace travel::aigc {

namespace {

std::vector<std::string> splitSentences(const std::string& text) {
    std::vector<std::string> sentences;
    std::string curr;
    size_t i = 0;
    while (i < text.size()) {
        // 中文句号/感叹号/问号 UTF-8 为 3 字节
        if (i + 2 < text.size()) {
            std::string ch = text.substr(i, 3);
            if (ch == "。" || ch == "！" || ch == "？") {
                curr += ch;
                if (!curr.empty()) {
                    sentences.push_back(curr);
                    curr.clear();
                }
                i += 3;
                continue;
            }
        }
        char c = text[i];
        curr.push_back(c);
        if (c == '.' || c == '!' || c == '?' || c == '\n') {
            if (curr.size() > 2) {
                sentences.push_back(curr);
            }
            curr.clear();
        }
        ++i;
    }
    if (!curr.empty()) {
        sentences.push_back(curr);
    }
    return sentences;
}

AigcAnimationResult buildLocalStoryboard(const DiaryEntry& diary,
                                         const std::string& visualStyle,
                                         const std::string& reasonNote) {
    AigcAnimationResult res;
    res.usedRemoteLlm = false;
    res.providerSummary = "本地智能分镜引擎（" + reasonNote + "）";
    res.overallTheme = diary.destination + " · " + visualStyle + " 旅游纪念动画";

    auto sentences = splitSentences(diary.content);
    if (sentences.empty()) {
        sentences.push_back("在" + diary.destination + "留下难忘的旅途记忆。");
    }

    // 第 1 幕：片头封面
    StoryboardFrame intro;
    intro.index = 0;
    intro.sceneTitle = "序幕 · " + diary.title;
    intro.narration = "目的地：" + diary.destination + " | 记录者：" + diary.authorName +
                      " | 视觉风格：" + visualStyle;
    if (!diary.imagePaths.empty()) {
        intro.imagePath = diary.imagePaths[0];
    }
    intro.durationMs = 2400;
    res.frames.push_back(std::move(intro));

    // 中间分镜：按句子切分最多 4 幕
    size_t maxScenes = (sentences.size() < 4) ? sentences.size() : 4;
    for (size_t i = 0; i < maxScenes; ++i) {
        StoryboardFrame f;
        f.index = static_cast<int>(res.frames.size());
        f.sceneTitle = "第 " + std::to_string(i + 1) + " 幕 · " + diary.destination + "印象";
        f.narration = sentences[i];
        if (!diary.imagePaths.empty()) {
            f.imagePath = diary.imagePaths[i % diary.imagePaths.size()];
        }
        f.durationMs = 2800;
        res.frames.push_back(std::move(f));
    }

    // 尾声幕
    StoryboardFrame outro;
    outro.index = static_cast<int>(res.frames.size());
    outro.sceneTitle = "尾声 · 下一站再见";
    outro.narration = "热度 " + std::to_string(diary.views) + " · 评分 " +
                      std::to_string(diary.averageRating()).substr(0, 3) +
                      " | 由个性化旅游系统 AIGC 模块生成";
    if (!diary.imagePaths.empty()) {
        outro.imagePath = diary.imagePaths.back();
    }
    outro.durationMs = 2400;
    res.frames.push_back(std::move(outro));
    return res;
}

}  // namespace

LlmEndpointConfig AigcAnimator::loadDefaultConfig() {
    LlmEndpointConfig cfg;
    if (const char* k = std::getenv("LLM_API_KEY"); k && k[0] != '\0') {
        cfg.apiKey = k;
    } else if (const char* k2 = std::getenv("OPENAI_API_KEY"); k2 && k2[0] != '\0') {
        cfg.apiKey = k2;
    }
    if (const char* u = std::getenv("LLM_API_BASE_URL"); u && u[0] != '\0') {
        cfg.apiBaseUrl = u;
    }
    if (const char* m = std::getenv("LLM_MODEL_NAME"); m && m[0] != '\0') {
        cfg.modelName = m;
    }

    // 尝试读取被 .gitignore 忽略的 config/secrets.json
    QFile f("config/secrets.json");
    if (cfg.apiKey.empty() && f.open(QIODevice::ReadOnly)) {
        QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject()) {
            QJsonObject obj = doc.object();
            if (obj.contains("api_key")) cfg.apiKey = obj["api_key"].toString().toStdString();
            if (obj.contains("api_base_url")) cfg.apiBaseUrl = obj["api_base_url"].toString().toStdString();
            if (obj.contains("model")) cfg.modelName = obj["model"].toString().toStdString();
        }
    }
    return cfg;
}

AigcAnimationResult AigcAnimator::generateStoryboard(const DiaryEntry& diary,
                                                     const std::string& visualStyle,
                                                     const LlmEndpointConfig& config) {
    if (config.apiKey.empty() || config.apiBaseUrl.empty()) {
        return buildLocalStoryboard(diary, visualStyle, "未配置在线 API Key，已启用离线分镜模式");
    }

    QNetworkAccessManager mgr;
    QNetworkRequest req(QUrl(QString::fromStdString(config.apiBaseUrl)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(config.apiKey));

    QJsonObject sysMsg;
    sysMsg["role"] = "system";
    sysMsg["content"] = "你是专业旅游短视频分镜导演。请只返回严格 JSON："
                        "{\"theme\":\"...\",\"frames\":[{\"sceneTitle\":\"...\",\"narration\":\"...\"}]}，"
                        "包含 4 到 5 个分镜，语言为简洁优美的中文。";

    QJsonObject userMsg;
    userMsg["role"] = "user";
    QString prompt = QString("请根据以下旅游日记生成【%1】风格的旅游动画分镜：\n标题：%2\n目的地：%3\n正文：%4")
                         .arg(QString::fromStdString(visualStyle))
                         .arg(QString::fromStdString(diary.title))
                         .arg(QString::fromStdString(diary.destination))
                         .arg(QString::fromStdString(diary.content));
    userMsg["content"] = prompt;

    QJsonArray messages;
    messages.append(sysMsg);
    messages.append(userMsg);

    QJsonObject body;
    body["model"] = QString::fromStdString(config.modelName);
    body["messages"] = messages;
    body["temperature"] = 0.7;

    QEventLoop loop;
    QTimer timeoutTimer;
    timeoutTimer.setSingleShot(true);
    QNetworkReply* reply = mgr.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeoutTimer, &QTimer::timeout, &loop, [&]() {
        reply->abort();
        loop.quit();
    });
    timeoutTimer.start(12000);
    loop.exec();

    if (reply->error() != QNetworkReply::NoError) {
        std::string err = reply->errorString().toStdString();
        reply->deleteLater();
        auto fallback = buildLocalStoryboard(diary, visualStyle, "在线 API 请求失败，已自动降级");
        fallback.errorMessage = err;
        return fallback;
    }

    QByteArray raw = reply->readAll();
    reply->deleteLater();

    QJsonDocument respDoc = QJsonDocument::fromJson(raw);
    QString contentText = respDoc.object()["choices"].toArray().first().toObject()["message"]
                              .toObject()["content"].toString();
    int lbrace = contentText.indexOf('{');
    int rbrace = contentText.lastIndexOf('}');
    if (lbrace >= 0 && rbrace > lbrace) {
        contentText = contentText.mid(lbrace, rbrace - lbrace + 1);
    }

    QJsonDocument sbDoc = QJsonDocument::fromJson(contentText.toUtf8());
    if (!sbDoc.isObject() || !sbDoc.object().contains("frames")) {
        return buildLocalStoryboard(diary, visualStyle, "大模型返回格式解析异常，已自动降级");
    }

    AigcAnimationResult res;
    res.usedRemoteLlm = true;
    res.providerSummary = "在线大模型 API (" + config.modelName + ")";
    res.overallTheme = sbDoc.object()["theme"].toString().toStdString();
    QJsonArray arr = sbDoc.object()["frames"].toArray();
    for (int i = 0; i < arr.size(); ++i) {
        QJsonObject fo = arr[i].toObject();
        StoryboardFrame f;
        f.index = i;
        f.sceneTitle = fo["sceneTitle"].toString().toStdString();
        f.narration = fo["narration"].toString().toStdString();
        if (!diary.imagePaths.empty()) {
            f.imagePath = diary.imagePaths[static_cast<size_t>(i) % diary.imagePaths.size()];
        }
        f.durationMs = 2800;
        res.frames.push_back(std::move(f));
    }
    if (res.frames.empty()) {
        return buildLocalStoryboard(diary, visualStyle, "大模型返回空分镜，已自动降级");
    }
    return res;
}

QImage AigcAnimator::renderFrame(const StoryboardFrame& frame,
                                 const std::string& destination,
                                 const std::string& visualStyle,
                                 double progress,
                                 int width,
                                 int height) {
    QImage canvas(width, height, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(QColor(18, 24, 38));

    QPainter p(&canvas);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    bool drewPhoto = false;
    if (!frame.imagePath.empty()) {
        QImage photo(QString::fromStdString(frame.imagePath));
        if (!photo.isNull()) {
            // Ken Burns 缓慢推镜缩放效果
            double scale = 1.0 + 0.12 * progress;
            QSize scaledSize(static_cast<int>(width * scale), static_cast<int>(height * scale));
            QImage scaled = photo.scaled(scaledSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            int dx = static_cast<int>((scaled.width() - width) * (0.3 + 0.4 * progress));
            int dy = static_cast<int>((scaled.height() - height) * 0.5);
            p.drawImage(0, 0, scaled, dx, dy, width, height);
            drewPhoto = true;
        }
    }

    if (!drewPhoto) {
        // 根据风格与分镜序号生成高级渐变艺术风景背景
        QLinearGradient grad(0, 0, width, height);
        if (visualStyle.find("水墨") != std::string::npos) {
            grad.setColorAt(0.0, QColor(34, 48, 60));
            grad.setColorAt(0.6, QColor(78, 96, 108));
            grad.setColorAt(1.0, QColor(200, 194, 180));
        } else if (visualStyle.find("赛博") != std::string::npos) {
            grad.setColorAt(0.0, QColor(24, 16, 62));
            grad.setColorAt(0.5, QColor(88, 28, 135));
            grad.setColorAt(1.0, QColor(14, 116, 144));
        } else {
            // 默认电影胶片暖色/自然风
            int hueShift = (frame.index * 32) % 360;
            grad.setColorAt(0.0, QColor::fromHsl((205 + hueShift) % 360, 140, 48));
            grad.setColorAt(0.55, QColor::fromHsl((225 + hueShift) % 360, 120, 72));
            grad.setColorAt(1.0, QColor::fromHsl((32 + hueShift) % 360, 170, 118));
        }
        p.fillRect(0, 0, width, height, grad);

        // 动态漂浮远山剪影 + 太阳/月亮装饰
        double drift = progress * 36.0;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 245, 210, 175));
        p.drawEllipse(QPointF(width * 0.78 - drift * 0.4, height * 0.25), 36, 36);

        QPainterPath hill1;
        hill1.moveTo(0, height);
        hill1.lineTo(0, height * 0.65);
        hill1.quadTo(width * 0.28 - drift, height * 0.42, width * 0.56 - drift * 0.5, height * 0.68);
        hill1.quadTo(width * 0.82, height * 0.52, width, height * 0.64);
        hill1.lineTo(width, height);
        hill1.closeSubpath();
        p.setBrush(QColor(15, 23, 42, 110));
        p.drawPath(hill1);

        QPainterPath hill2;
        hill2.moveTo(0, height);
        hill2.lineTo(0, height * 0.76);
        hill2.quadTo(width * 0.35 + drift * 0.6, height * 0.58, width * 0.72 + drift * 0.3, height * 0.78);
        hill2.lineTo(width, height * 0.70);
        hill2.lineTo(width, height);
        hill2.closeSubpath();
        p.setBrush(QColor(15, 23, 42, 165));
        p.drawPath(hill2);
    }

    // 底部电影字幕遮罩
    QLinearGradient maskGrad(0, height * 0.48, 0, height);
    maskGrad.setColorAt(0.0, QColor(0, 0, 0, 0));
    maskGrad.setColorAt(0.45, QColor(8, 12, 22, 175));
    maskGrad.setColorAt(1.0, QColor(8, 12, 22, 235));
    p.fillRect(0, static_cast<int>(height * 0.48), width, height, maskGrad);

    // 左上角目的地与风格徽章
    QRect badgeRect(24, 22, 250, 32);
    p.setBrush(QColor(15, 23, 42, 170));
    p.setPen(QPen(QColor(255, 255, 255, 80), 1));
    p.drawRoundedRect(badgeRect, 14, 14);
    p.setPen(QColor(248, 250, 252));
    p.setFont(QFont("Microsoft YaHei", 10, QFont::Bold));
    p.drawText(badgeRect.adjusted(12, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft,
               QString::fromStdString(destination + " · " + visualStyle));

    // 标题与旁白（随 progress 淡入）
    int alpha = static_cast<int>(std::min(1.0, progress * 3.5 + 0.25) * 255.0);
    p.setPen(QColor(255, 255, 255, alpha));
    p.setFont(QFont("Microsoft YaHei", 17, QFont::Bold));
    p.drawText(QRect(28, height - 135, width - 56, 36), Qt::AlignLeft | Qt::AlignVCenter,
               QString::fromStdString(frame.sceneTitle));

    p.setPen(QColor(226, 232, 240, alpha));
    p.setFont(QFont("Microsoft YaHei", 11));
    p.drawText(QRect(28, height - 92, width - 56, 72), Qt::AlignLeft | Qt::TextWordWrap,
               QString::fromStdString(frame.narration));

    // 底部播放进度细条
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 50));
    p.drawRect(0, height - 5, width, 5);
    p.setBrush(QColor(56, 189, 248));
    p.drawRect(0, height - 5, static_cast<int>(width * progress), 5);

    p.end();
    return canvas;
}

std::string AigcAnimator::exportAnimation(const AigcAnimationResult& result,
                                          const std::string& destination,
                                          const std::string& visualStyle,
                                          const std::string& outputDir) {
    QDir dir;
    QString qOut = QString::fromStdString(outputDir);
    if (!dir.mkpath(qOut)) {
        return "";
    }

    int imgIdx = 0;
    for (const auto& frame : result.frames) {
        for (int step = 0; step < 12; ++step) {
            double prog = static_cast<double>(step) / 11.0;
            QImage img = renderFrame(frame, destination, visualStyle, prog, 960, 540);
            QString fname = QString("%1/frame_%2.png").arg(qOut).arg(imgIdx++, 4, 10, QChar('0'));
            img.save(fname);
        }
    }

    // 若本机存在 ffmpeg，自动合成为 MP4
    QString mp4Path = qOut + "/travel_animation.mp4";
    QProcess proc;
    proc.start("ffmpeg", {"-y", "-framerate", "6", "-i", qOut + "/frame_%04d.png",
                          "-c:v", "libx264", "-pix_fmt", "yuv420p", mp4Path});
    if (proc.waitForFinished(15000) && proc.exitCode() == 0 && QFile::exists(mp4Path)) {
        return mp4Path.toStdString();
    }
    return qOut.toStdString();
}

}  // namespace travel::aigc
