### 相关的Issue

在 AIGC 旅游动画中新增接口智能识别与视觉大模型下拉选择，并将「AI 智游对话」界面全面重构为现代双栏桌面对话体验。

### 原因（目的、解决的问题等）

1. 让用户在 AIGC 分区粘贴任意 API Key/接口地址（或已在对话页保存配置）时无需反复手动挑选平台，自动识别引擎并展示对应视觉大模型列表；
2. 彻底升级 AI 智游对话 UI，达到主流桌面端 AI 对话产品的视觉质感与易用性。

### 描述（做了什么，变更了什么）

1. **智能接口识别与视觉模型拉取**（`include/aigc/llm_client.h`、`src/aigc/llm_client.cpp`、`tests/test_llm_api.cpp`）：
   - 新增 `detectChatProvider(...)`、`detectAigcProvider(...)`、`presetAigcModels(...)`、`listAigcModels(...)`，依据密钥前缀（`AIza...` / `sk-ant-...` / `bce-v3/...` / 智谱格式）与接口域名实时自动判定厂商并拉取真实可用视觉模型清单。
2. **AIGC 旅游动画配置区升级**（`include/ui/diary_main_window.h`、`src/ui/diary_main_window.cpp`、`src/ui/unified_app_window.cpp`）：
   - 将原纯文本模型框升级为可编辑 **「视觉大模型」下拉选择框** + **「拉取可用模型」** 按钮 + 实时 **智能识别状态徽标**；
   - 启动时及对话页保存配置时自动触发 `syncAigcConfigFromSaved()` 跨模块同步密钥并自动切换匹配引擎。
3. **「AI 智游对话」旗舰双栏桌面 UI 重构**（`src/ui/ai_chat_widget.h`、`src/ui/ai_chat_widget.cpp`）：
   - **左侧会话与角色面板**：支持 `+ 新建旅游对话`、多会话自由切换、4 大旅行顾问角色（全能行程规划师 / 资深避坑美食家 / 人文历史讲解员 / 摄影出片向导）以及底部活跃引擎状态卡。
   - **右侧现代对话主舞台**：顶部极简模型切换栏 + **可折叠 API 密钥抽屉**（支持粘贴 Key 自动识别、测试拉取模型、一键保存并同步至 AIGC）；居中欢迎页 + **2×2 交互引导卡片**；**原生 Qt 气泡消息卡片**（用户渐变蓝右对齐气泡 + AI 渐变头像白卡 + 模型耗时徽标 + **一键复制** + 内联 **「★ 定位到高德实景地图」** 胶囊 + 429 报错时 **一键切换免费模型 `gemini-3.5-flash-lite`** 按钮）；底部现代悬浮胶囊输入栏。

### 测试用例（新增、改动、可能影响的功能）

1. 扩充 `tests/test_llm_api.cpp` 新增 `testSmartProviderDetection()` 覆盖 Gemini / Claude / 百度 / 豆包 / 通义万相 / 硅基流动 / Ollama 智能识别；全量编译通过，`ctest` 4/4（100% PASS）。
2. 实机截屏逐页复核：AI 智游对话欢迎页（2×2 卡片）、活跃多气泡对话页（头像/复制/高德胶囊）以及 AIGC Tab 3（智能识别徽标 + 视觉大模型下拉选择 + 实时 AI 动画）均渲染规整清晰。
