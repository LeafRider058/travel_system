### 该问题是怎么引起的？

用户在「AI 智游对话」或「AIGC 旅游微电影」中切换至 **智谱开放平台（BigModel）** 时触发 **HTTP 401**：
1. **残留旧平台官方地址导致发错域名**：当本地 `config/secrets.json` 此前保存了 Gemini 官方地址（`https://generativelanguage.googleapis.com`）时，切换下拉框或粘贴智谱密钥未清空/替换旧官方地址，且识别函数优先按旧 URL 判定，导致智谱 Bearer Key 被发送到 Google 接口或裸 Base URL（缺少 `/videos/generations`）返回 HTTP 401；
2. **智谱鉴权与 `/models` 兼容性问题**：部分智谱 Key/网关对直传密钥、`/models` 枚举接口或含不可见复制字符（空格、`Bearer `、零宽字符）敏感。

### 重现步骤

1. 在本地已有 Gemini 配置的情况下，打开「AI 智游对话」或「AIGC 旅游微电影」粘贴智谱 API Key 并点击「测试/拉取模型」或「生成 AI 旅游电影」。
2. 观察到接口地址仍残留 `https://generativelanguage.googleapis.com` 或请求直接报 `HTTP 401`。

### 报错信息

`HTTP 401`（鉴权失败 / Token 非法或发错厂商域名）。
