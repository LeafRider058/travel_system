### 该问题是怎么引起的？

此前对话大模型仅预置了 6 家厂商（Google Gemini、DeepSeek、通义千问、智谱、硅基流动、通用 OpenAI），尚未原生支持 **Anthropic Claude（`/v1/messages`）** 协议、**本地免 Key Ollama** 以及**字节豆包（火山方舟 `/api/v3`）、月之暗面 Kimi、腾讯混元、百度千帆文心（`/v2`）、MiniMax、零一万物 Yi、xAI Grok、OpenRouter** 等市面上常见主流大模型。

### 重现步骤

1. 打开「AI 智游对话」模块，查看「大模型引擎」下拉列表，仅含 6 家厂商。
2. 尝试接入 Anthropic Claude 原生 Key 或火山方舟 `/api/v3`、百度千帆 `/v2`、本地免 Key Ollama，缺少预设与原生协议适配。

### 报错信息

无崩溃，属于市面上主流大模型全协议兼容扩展需求。
