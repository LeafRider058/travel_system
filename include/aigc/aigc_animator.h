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

class AigcAnimator {
public:
    using ProgressCallback = std::function<void(int currentStep, int totalSteps, const QString& statusText)>;

    // 读取本地环境变量或 config/secrets.json（不硬编码密钥）
    static LlmEndpointConfig loadDefaultConfig();

    // 根据日记内容与拍摄照片，调用真实 AI 生成模型产出每个分镜的真实 AI 画面或真实 AI MP4 视频
    static AigcAnimationResult generateAiAnimation(const DiaryEntry& diary,
                                                   const std::string& visualStyle,
                                                   const LlmEndpointConfig& config,
                                                   ProgressCallback onProgress = nullptr);

    // 25fps 流畅电影运镜渲染：支持真实 AI 图像 Ken Burns 缩放平移、双分镜交叉淡入淡出转场与光斑粒子
    static QImage renderAnimatedFrame(const StoryboardFrame& currentFrame,
                                      const StoryboardFrame* nextFrame,
                                      const std::string& destination,
                                      const std::string& visualStyle,
                                      double progress,
                                      int totalFrames,
                                      int width = 760,
                                      int height = 420);

    // 导出动画：若已由 CogVideoX/Wanx 生成真实 MP4 则直接返回，否则将 AI 运镜序列合成为 MP4 或高清帧序列
    static std::string exportAnimation(const AigcAnimationResult& result,
                                       const std::string& destination,
                                       const std::string& visualStyle,
                                       const std::string& outputDir);
};

}  // namespace travel::aigc
