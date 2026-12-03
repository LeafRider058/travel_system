### 相关的Issue

全面兼容市面上全部主流对话与视觉大模型（涵盖 Google Gemini 原生、Anthropic Claude 原生、OpenAI 兼容全系 17 家厂商与 8 大 AIGC 视觉引擎）。

### 原因（目的、解决的问题等）

让用户无论手头持有哪一家国际/国内商业大模型 API Key，或在本机运行免 Key 的 Ollama 离线大模型，都能在下拉菜单一键切换、自动填充官方地址与常用模型、实时测试连接并拉取模型列表。

### 描述（做了什么，变更了什么）

1. **完整覆盖三大底层原生协议与 17 家主流对话大模型**（`include/common/diary_types.h`、`include/aigc/llm_client.h`、`src/aigc/llm_client.cpp`）：
   - **Google Gemini 原生协议**（`POST /v1beta/models/{model}:generateContent` + `x-goog-api-key`）；
   - **Anthropic Claude 原生协议**（`POST /v1/messages` + `x-api-key` + `anthropic-version: 2023-06-01` + `/v1/models` 模型拉取）；
   - **OpenAI 兼容协议（支持 `/v1`、`/v2`、`/v3`、`/v4` 智能路径规范化与 `reasoning_content` 推理字段兼容）**：覆盖 OpenAI (GPT)、DeepSeek、阿里云通义千问、字节火山方舟豆包（`/api/v3`）、月之暗面 Kimi、智谱 GLM（`/api/paas/v4`）、腾讯混元、百度千帆文心（`/v2`）、MiniMax、零一万物 Yi、硅基流动、xAI Grok、OpenRouter、**本地 Ollama（免 Key 直连）** 及自定义 OneAPI / NewAPI 中转站。
2. **AIGC 视觉引擎扩展至 8 大引擎**（`src/aigc/aigc_animator.cpp`、`src/ui/diary_main_window.cpp`）：
   - 新增 **智谱 CogView-4** 与 **字节火山方舟豆包 Seedream** 生图接口支持，并统一支持 `/v1|/v2|/v3|/v4` 路径规范化。
3. **UI 与单元测试同步升级**（`src/ui/ai_chat_widget.cpp`、`src/ui/unified_app_window.cpp`、`tests/test_llm_api.cpp`）：
   - 对话页引擎下拉框动态载入全部 17 家厂商，切换本地 Ollama 时自动放行无 Key 请求并显示友好提示；
   - 扩充 `tests/test_llm_api.cpp` 覆盖 17 家厂商预设、Anthropic Claude 原生消息解析、`/v2|/v3|/v4` 路径构建、DeepSeek-R1 推理字段及 Ollama 免 Key 规则。

### 测试用例（新增、改动、可能影响的功能）

1. 全量编译零错误零警告。
2. 运行 `ctest --test-dir build --output-on-failure`，4/4 测试套件（`core_tests`、`member_c_unit_and_benchmark`、`member_b_unit_and_benchmark`、`llm_protocol_tests`）100% PASS。
3. 实机截屏复核新版 AI 智游对话页面渲染清晰、布局规整。
