### 相关的Issue

修复用户在「AI 智游对话」与「AIGC 旅游微电影」中接入智谱平台（BigModel）时出现 `HTTP 401` 的鉴权与接口地址串台问题。

### 原因（目的、解决的问题等）

确保用户从 Gemini / 其他平台切换至智谱（GLM 对话、CogVideoX 真视频、CogView 生图）时，自动清空/替换旧平台的官方地址、自动清洗粘贴密钥、兼容直传 Bearer 与标准 HS256 JWT 双鉴权并在智谱 `/models` 受限时自动走轻量对话探活。

### 描述（做了什么，变更了什么）

1. **密钥清洗、官方域名判定与智谱双鉴权**（`include/aigc/llm_client.h`、`src/aigc/llm_client.cpp`）：
   - 新增 `sanitizeApiKey(...)`（自动去除首尾空白、误粘贴的 `Bearer `、引号与不可见零宽字符）、`isOfficialDefaultBaseUrl(...)` 与标准 `buildZhipuJwtToken(...)`（HS256 + `sign_type: SIGN` + 毫秒级时间戳）；
   - 调整 `detectChatProvider` / `detectAigcProvider` 优先级：当输入框为旧厂商官方默认地址时，新粘贴的高辨识度 API Key（如智谱 `id.secret`、Gemini `AIza...`、Claude `sk-ant-...`）优先接管识别；
   - 在 `chat`、`testConnectionAndListModels`、`listAigcModels` 中新增跨平台官方域名防串台纠偏、智谱 401 自动 HS256 JWT 重试以及 `/models` 受限时自动回退 `glm-4-flash` 极轻量探活，并在真正鉴权失败时给出清晰的通用 Key vs 编程套餐（`/api/coding/paas/v4`）排查提示。
2. **AIGC 云端端点解析与智谱视频/生图鉴权修复**（`src/aigc/aigc_animator.cpp`）：
   - 新增 `resolveAigcEndpointUrl(...)` 阻止旧平台官方地址串台并自动补齐 `/videos/generations`、`/images/generations` 子路径；
   - `generateRealVideoViaZhipuCogVideoX` 与 `ZhipuCogView` 均接入密钥清洗与 401 自动 HS256 JWT 重试，并优化 `cogvideox-flash` 请求参数（支持同步 AI 音效与 30fps）。
3. **UI 层自动清空/切换旧官方接口地址**（`src/ui/diary_main_window.cpp`、`src/ui/ai_chat_widget.cpp`）：
   - 在 AIGC 页切换引擎或粘贴新 Key 时自动清空旧厂商官方地址（仅保留自定义代理地址），在对话页识别新 Key 时自动将旧厂商官方地址替换为新厂商默认地址，并完善 401 诊断气泡说明。
4. **单元测试补充**（`tests/test_llm_api.cpp`）：新增密钥清洗、智谱 JWT 签发及“残留 Gemini 地址时粘贴智谱 Key 正确切换”回归测试。

### 测试用例（新增、改动、可能影响的功能）

1. 全量编译零报错，自动更新最外层快捷方式 `智游·个性化旅游系统.lnk`。
2. `ctest` 全部 **4/4 (100% PASS)**（含新增智谱鉴权与 URL 防串台回归测试）。
