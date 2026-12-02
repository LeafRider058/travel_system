### 相关的Issue

项目初始化：配置 C++ 项目 `.gitignore` 与三人 AI 协作开发规划文档。

### 原因（目的、解决的问题等）

1. 防止 C/C++ 编译产物、CMake/Qt 构建缓存、IDE 配置、AIGC 临时输出及大模型 API 密钥被误提交到远程仓库。
2. 依据课程 PPT 要求，明确 C++17 + Qt 6 技术栈、自研核心数据结构红线、三人模块分工、AI 结对开发规范、大模型评测标准与 2026.9—2027.1 里程碑计划。

### 描述（做了什么，变更了什么）

1. 新增 `.gitignore`：覆盖 C/C++ 编译链接产物、CMake/Qt 生成文件、主流 IDE 配置、运行日志与敏感密钥文件。
2. 新增 `docs/AI_COLLABORATION_PLAN.md`：完整规划数据规模底线、系统分层架构、仓库目录结构、三人分工矩阵、AI 协作工作流、Git 分支与提交规范、排期及 8 项课程文档分工。
3. 更新 `.gitee/ISSUE_TEMPLATE.zh-CN.md` 与 `.gitee/PULL_REQUEST_TEMPLATE.zh-CN.md`，记录本次任务详情。

### 测试用例（新增、改动、可能影响的功能）

1. 验证 `git status` 与 `git push` 正常，新增文件均正确纳入版本控制。
2. 验证提交身份已切换为全局配置的 `RobyYoung <2830143442@qq.com>`。
3. 核对 `docs/AI_COLLABORATION_PLAN.md` 覆盖课程 PPT 全部核心功能与交付格式要求。
