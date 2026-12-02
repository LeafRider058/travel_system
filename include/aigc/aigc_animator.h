#pragma once

#include <QImage>
#include <QString>
#include <string>
#include <vector>

#include "common/diary_types.h"

namespace travel::aigc {

struct LlmEndpointConfig {
    std::string apiBaseUrl = "https://api.openai.com/v1/chat/completions";
    std::string modelName = "gpt-4o-mini";
    std::string apiKey;  // 优先从环境变量 LLM_API_KEY / OPENAI_API_KEY 或 config/secrets.json 读取
};

class AigcAnimator {
public:
    // 读取本地环境变量或 config/secrets.json（不硬编码密钥）
    static LlmEndpointConfig loadDefaultConfig();

    // 根据日记内容与拍摄照片生成旅游动画分镜（若配置了 API Key 则调用大模型 API，否则平滑降级到本地智能分镜引擎）
    static AigcAnimationResult generateStoryboard(const DiaryEntry& diary,
                                                  const std::string& visualStyle,
                                                  const LlmEndpointConfig& config);

    // 将任意一帧分镜渲染为高颜值动画画面（支持 Ken Burns 缩放平移动画进度 progress in [0, 1]）
    static QImage renderFrame(const StoryboardFrame& frame,
                              const std::string& destination,
                              const std::string& visualStyle,
                              double progress,
                              int width = 760,
                              int height = 420);

    // 若本机已安装 ffmpeg，可将分镜序列导出为 MP4 旅游短视频；否则导出分镜 PNG 序列目录
    static std::string exportAnimation(const AigcAnimationResult& result,
                                       const std::string& destination,
                                       const std::string& visualStyle,
                                       const std::string& outputDir);
};

}  // namespace travel::aigc
