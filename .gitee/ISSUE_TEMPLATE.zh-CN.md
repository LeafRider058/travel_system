### 该问题是怎么引起的？

用户在「AI 智游对话」接入 Google Gemini 免费层 Key 后，拉取模型列表时未过滤非对话模型也未按免费额度优先级排序，导致默认选中了 Free Tier 额度为 0 的付费专属模型（如 `gemini-4-neon`），触发 `HTTP 429 RESOURCE_EXHAUSTED (limit: 0)`；且报错提示未区分「模型免费额度为 0」与「网络/Key 无效」。

### 重现步骤

1. 在「AI 智游对话」填入 Google Gemini Free Tier API Key 并点击「测试连接 / 拉取模型」。
2. 发送对话，若选中 `gemini-4-neon` 等付费专属模型则返回 `HTTP 429 limit: 0`。

### 报错信息

`HTTP 429 · RESOURCE_EXHAUSTED: ... limit: 0, model: gemini-4-neon`
