#pragma once

#include <QImage>
#include <QString>
#include <functional>
#include <string>
#include <vector>

#include "common/diary_types.h"

namespace travel::aigc {

struct LlmEndpointConfig {
    AigcProvider provider = AigcProvider::PollinationsFreeAI;
    std::string apiBaseUrl;
    std::string modelName;
    std::string apiKey;  // 优先从环境变量或 config/secrets.json 读取；Pollinations 模式免 Key
};

struct AigcVideoRequest {
    std::string title;                    // 可选；为空时自动从描述摘取
    std::string location;                 // 可选；场景/地点标签（用于字幕与实景天气物理）
    std::string description;              // 用户自由输入的文字描述 / 镜头与故事要求
    std::vector<std::string> photoPaths;  // 用户本地上传的拍摄照片（0..N，与游记完全解耦）
    std::string visualStyle;              // 视觉画风标签
};

class AigcAnimator {
public:
    using ProgressCallback = std::function<void(int currentStep, int totalSteps, const QString& statusText)>;

    // 读取本地环境变量或 config/secrets.json（不硬编码密钥）
    static LlmEndpointConfig loadDefaultConfig();

    // 独立创作通道：直接基于用户上传的拍摄照片 + 文字描述生成 AI 分镜动画或真实 AI MP4 视频（无需关联游记）
    static AigcAnimationResult generateFromRequest(const AigcVideoRequest& req,
                                                   const LlmEndpointConfig& config,
                                                   ProgressCallback onProgress = nullptr);

    // 根据日记内容与拍摄照片，调用真实 AI 生成模型产出每个分镜的真实 AI 画面或真实 AI MP4 视频
    static AigcAnimationResult generateAiAnimation(const DiaryEntry& diary,
                                                   const std::string& visualStyle,
                                                   const LlmEndpointConfig& config,
                                                   ProgressCallback onProgress = nullptr);

    // 30fps 2.5D 实景物理动效电影渲染：子像素平滑无人机运镜、实景动态天气物理（飘雪/水波/落花/云海丁达尔光）、
    // 电影光晕溶变转场与 2.35:1 宽银幕影院字幕
    static QImage renderAnimatedFrame(const StoryboardFrame& currentFrame,
                                      const StoryboardFrame* nextFrame,
                                      const std::string& destination,
                                      const std::string& visualStyle,
                                      double progress,
                                      int totalFrames,
                                      int width = 760,
                                      int height = 420);

    // 导出视频到用户指定的本地文件路径（返回实际保存路径；若无 ffmpeg 且未生成云端 MP4 则自动保存为原生 24fps .avi）
    static std::string exportAnimationToFile(const AigcAnimationResult& result,
                                             const std::string& label,
                                             const std::string& visualStyle,
                                             const std::string& targetFilePath,
                                             ProgressCallback onProgress = nullptr);

    // 导出动画：若已由云端文生视频引擎（CogVideoX / Wanx / Wan2.1 / Seedance）生成真实 MP4 则直接返回，
    // 否则将 24fps 2.5D 物理动效电影合成为 MP4 或零依赖原生 MJPEG AVI 视频
    static std::string exportAnimation(const AigcAnimationResult& result,
                                       const std::string& destination,
                                       const std::string& visualStyle,
                                       const std::string& outputDir);
};

}  // namespace travel::aigc
