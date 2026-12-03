### 相关的Issue

优化 Google Gemini 模型默认项与自动拉取排序（优先置顶免费额度友好的 `flash-lite` 对话模型），并针对 `HTTP 429 / limit: 0` 给出清晰可操作的切换指引。

### 原因（目的、解决的问题等）

避免免费层（Free Tier）Gemini Key 用户在拉取模型列表后默认落到仅限付费账号可用的 `gemini-4-neon` 等模型上而反复遭遇 429 配额为 0 报错。

### 描述（做了什么，变更了什么）

1. `src/aigc/llm_client.cpp`：
   - 将 Google Gemini 默认推荐模型更新为免费层可用的 `gemini-3.5-flash-lite`；
   - `testConnectionAndListModels()` 拉取 `/v1beta/models` 时按 `supportedGenerationMethods` 过滤掉非对话模型（embedding / tts / image 等），并按 `flash-lite` → `flash` → 其余旗舰模型排序置顶。
2. `src/ui/ai_chat_widget.cpp`：
   - 识别 `HTTP 429 / RESOURCE_EXHAUSTED / limit: 0` 报错，明确告知用户 Key 与网络均已连通，直接引导改选 `gemini-3.5-flash-lite` 等免费额度模型或开启计费。

### 测试用例（新增、改动、可能影响的功能）

1. 全量重新编译与 `ctest --test-dir build --output-on-failure`，4/4 测试套件 100% PASS。
