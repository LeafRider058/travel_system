#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace travel {

enum class CompressionAlgo : uint8_t {
    None = 0,
    Huffman = 1,
    LZ77 = 2
};

enum class FullTextAlgo : uint8_t {
    InvertedIndex = 0,
    KMP = 1,
    BoyerMoore = 2,
    ACAutomaton = 3
};

enum class ExactIndexAlgo : uint8_t {
    HashTable = 0,
    SkipList = 1
};

enum class DiarySortMode : uint8_t {
    Hotness = 0,
    Rating = 1,
    CompositeInterest = 2
};

struct DiaryComment {
    std::string author;
    double rating = 5.0;
    std::string content;
    std::string source;  // 如：携程游客点评 / 马蜂窝游记评论 / 本站用户
    std::string date;
};

struct DiaryEntry {
    int id = 0;
    std::string title;
    std::string authorId;
    std::string authorName;
    std::string destination;
    std::string sourceInfo;  // 游记来源说明（如马蜂窝/携程真实游记整理）
    std::vector<std::string> tags;
    std::string content;
    std::vector<std::string> imagePaths;
    std::vector<std::string> videoPaths;
    std::vector<DiaryComment> comments;
    int views = 0;              // 浏览量即热度
    double ratingSum = 0.0;     // 评分总和
    int ratingCount = 0;        // 评分人数
    int64_t createdAt = 0;      // Unix 时间戳（秒）
    CompressionAlgo compressionAlgo = CompressionAlgo::Huffman;
    size_t originalContentBytes = 0;
    size_t compressedContentBytes = 0;

    double averageRating() const {
        return ratingCount > 0 ? (ratingSum / static_cast<double>(ratingCount)) : 0.0;
    }

    double compressionRatio() const {
        if (originalContentBytes == 0) {
            return 1.0;
        }
        return static_cast<double>(compressedContentBytes) / static_cast<double>(originalContentBytes);
    }
};

struct CompressionMetrics {
    CompressionAlgo algo = CompressionAlgo::None;
    size_t originalBytes = 0;
    size_t compressedBytes = 0;
    double encodeMs = 0.0;
    double decodeMs = 0.0;
    bool losslessVerified = false;

    double ratio() const {
        if (originalBytes == 0) {
            return 1.0;
        }
        return static_cast<double>(compressedBytes) / static_cast<double>(originalBytes);
    }
};

struct BenchmarkRow {
    std::string category;
    std::string algorithm;
    std::string datasetDesc;
    double timeMs = 0.0;
    std::string extraMetric;
};

enum class AigcProvider : uint8_t {
    PollinationsFreeAI = 0,   // 免 Key 实时 AI 扩散生图 + 30fps 2.5D 实景物理动效电影
    ZhipuCogVideoX = 1,       // 智谱 BigModel CogVideoX-Flash（官方免费真 AI 视频 MP4）
    DashScopeWanxVideo = 2,   // 阿里云百炼 通义万相 Wanx 2.1 真 AI 视频 MP4
    SiliconFlowWanVideo = 3,  // 硅基流动 Wan2.1 真 AI 视频 MP4
    VolcengineSeedance = 4,   // 字节火山方舟 豆包 Seedance 真 AI 视频 MP4
    GeminiNativeImage = 5,    // Google Gemini 原生图像生成 + 2.5D 实景动效电影
    ZhipuCogView = 6,         // 智谱 BigModel CogView-3-Flash / CogView-4 生图
    DashScopeWanx = 7,        // 阿里云百炼 通义万相 Wanx 生图 API
    VolcengineSeedream = 8,   // 字节火山方舟 豆包 Seedream 生图 API
    SiliconFlowFlux = 9,      // 硅基流动 FLUX.1-schnell 生图 API
    OpenAICompatible = 10     // OpenAI DALL-E 3 / gpt-image-1 / 兼容中转 API
};

enum class ChatProvider : uint8_t {
    GoogleGemini = 0,      // Google Gemini 原生 REST API (:generateContent)
    AnthropicClaude = 1,   // Anthropic Claude 原生 Messages API (/v1/messages)
    OpenAI = 2,            // OpenAI ChatGPT / GPT-4o / GPT-4.1
    DeepSeek = 3,          // DeepSeek 深度求索
    DashScopeQwen = 4,     // 阿里云百炼 通义千问 Qwen
    VolcengineDoubao = 5,  // 字节火山方舟 豆包 Doubao
    MoonshotKimi = 6,      // 月之暗面 Kimi (Moonshot)
    ZhipuGlm = 7,          // 智谱清言 GLM (BigModel)
    TencentHunyuan = 8,    // 腾讯混元 Hunyuan
    BaiduQianfan = 9,      // 百度千帆 文心一言 ERNIE (v2)
    MiniMax = 10,          // MiniMax 海螺大模型
    LingyiYi = 11,         // 零一万物 Yi
    SiliconFlow = 12,      // 硅基流动 SiliconFlow
    XaiGrok = 13,          // xAI Grok
    OpenRouter = 14,       // OpenRouter 全球主流模型聚合
    OllamaLocal = 15,      // 本地大模型 Ollama（免 Key 离线）
    OpenAICompatible = 16  // 自定义 OpenAI 兼容 / OneAPI / NewAPI 中转站
};

struct ChatMessage {
    std::string role;     // "user" 或 "assistant"
    std::string content;
};

struct StoryboardFrame {
    int index = 0;
    std::string sceneTitle;
    std::string narration;
    std::string imagePrompt;  // 发送给大模型的英文/多模态生图提示词
    std::string imagePath;    // 本地用户照片或 AI 生成后缓存的真实图片路径
    bool generatedByAi = false;
    int durationMs = 3000;
};

struct AigcAnimationResult {
    bool usedRemoteAi = false;
    bool hasRealVideo = false;
    std::string providerSummary;
    std::string overallTheme;
    std::vector<StoryboardFrame> frames;
    std::string exportedVideoPath;
    std::string errorMessage;
};

inline std::string compressionAlgoName(CompressionAlgo algo) {
    switch (algo) {
        case CompressionAlgo::Huffman: return "Huffman";
        case CompressionAlgo::LZ77: return "LZ77";
        default: return "None";
    }
}

inline std::string fullTextAlgoName(FullTextAlgo algo) {
    switch (algo) {
        case FullTextAlgo::InvertedIndex: return "倒排索引 (InvertedIndex)";
        case FullTextAlgo::KMP: return "KMP";
        case FullTextAlgo::BoyerMoore: return "Boyer-Moore";
        case FullTextAlgo::ACAutomaton: return "AC自动机 (Aho-Corasick)";
    }
    return "Unknown";
}

}  // namespace travel
