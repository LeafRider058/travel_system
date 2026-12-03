### 相关的Issue

接入 Google Gemini 原生 API（对话 + 原生图像生成）并新增「AI 智游对话助手」模块（同时兼容 DeepSeek / 通义千问 / 智谱 GLM / 硅基流动 / OpenAI 及自定义中转站）。

### 原因（目的、解决的问题等）

1. 满足接入 Google Gemini 接口的实际需求（同时支持直连和代理/中转 Base URL，并支持在线拉取账户下最新可用 Gemini 模型列表）；
2. 新增多轮对话大语言模型行程规划顾问，并与高德实景地图实现景点识别 → 一键定位闭环；
3. 修复此前 OpenAI 与硅基流动生图字段混传及界面报错不可见问题。

### 描述（做了什么，变更了什么）

1. **自研多厂商大模型客户端**（`include/aigc/llm_client.h`、`src/aigc/llm_client.cpp`、`include/common/diary_types.h`）：
   - 实现 **Google Gemini 原生 REST 协议**：多轮对话 `POST /v1beta/models/{model}:generateContent`（`x-goog-api-key`、`systemInstruction`、`contents`）、原生图像生成 `responseModalities: ["TEXT","IMAGE"]` + `imageConfig.aspectRatio: "16:9"`（Base64 `inlineData` 解码）与模型拉取 `GET /v1beta/models`。
   - 同时兼容 **DeepSeek / 阿里云通义千问 / 智谱 GLM / 硅基流动 / OpenAI 及任意中转站**（`/v1/chat/completions` 与 `/v1/models`）。
   - 支持环境变量（`GEMINI_API_KEY` 等）与本地 `config/secrets.json`（已忽略入库）安全共享保存。
2. **AIGC 动画模块升级**（`src/aigc/aigc_animator.cpp`、`include/ui/diary_main_window.h`、`src/ui/diary_main_window.cpp`）：
   - 新增 `Google Gemini 原生AI生图` 引擎选项，默认 `gemini-2.5-flash-image`；
   - 界面新增「接口地址（Base URL）」与「模型名」输入框及真实错误诊断回显；
   - 严格拆分硅基流动（仅传 `image_size`）与 OpenAI（仅传 `size`）请求体，消除 400 隐患。
3. **新增「AI 智游对话助手」界面**（`src/ui/ai_chat_widget.h`、`src/ui/ai_chat_widget.cpp`、`src/ui/app_icons.h`、`src/ui/unified_app_window.h/.cpp`、`src/ui/main.cpp`）：
   - 接入左侧主导航栏第 5 项「AI 智游对话」与首页「Gemini AI 对话规划」直达入口；
   - 内置「测试连接 / 拉取模型」、本地安全保存、快捷提问胶囊、未配 Key 时的 459 景点本地知识库预览，以及回复中识别景点后动态生成的「★ 定位到高德实景地图」快捷按钮。
4. **新增协议单元测试**（`tests/test_llm_api.cpp`、`CMakeLists.txt`）：
   - 新增 `test_llm_api` 注册至 CTest，离线覆盖 Gemini/OpenAI URL 规范化、文本/错误 JSON 解析及 Gemini `inlineData` Base64 图像解码。

### 测试用例（新增、改动、可能影响的功能）

1. 全量编译（含 `travel_system` 与 `test_llm_api`）零错误零警告。
2. 运行 `ctest --test-dir build --output-on-failure`，4/4 测试套件（`core_tests`、`member_c_unit_and_benchmark`、`member_b_unit_and_benchmark`、`llm_protocol_tests`）100% PASS。
3. 实机截屏复核：首页 5 项导航与 4 个 Hero 按钮、AI 智游对话页（含 Gemini 配置、回答卡片与高德定位胶囊）以及升级后的 AIGC Tab 3 界面全部渲染正常。
