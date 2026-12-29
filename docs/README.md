# 文档总导航

本目录集中存放 **智游（travel_system）** 的课程交付资料、模块设计说明、性能与体验记录以及协作规划。

> 返回项目主页：[README.md](../README.md) ｜ [English README](../README.en.md) ｜ 仓库规范：[AGENTS.md](../AGENTS.md)

## 1. 课程交付资料对照

| 课程要求资料 | 对应文档 |
| :--- | :--- |
| ① 软件开发任务描述 | [01_requirements.md](01_requirements.md) §1 |
| ② 功能需求说明和分析 | [01_requirements.md](01_requirements.md) §2–§4 |
| ③ 总体方案设计说明 | [02_architecture.md](02_architecture.md) |
| ④ 数据结构说明和数据字典 | [03_data_dictionary.md](03_data_dictionary.md)、[../data/README.md](../data/README.md) |
| ⑤ 各模块设计说明 | [04_routing_detail.md](04_routing_detail.md)、[06_member_c_design_and_test.md](06_member_c_design_and_test.md)、[07_recommend_query_detail.md](07_recommend_query_detail.md)、[11_vector_tiles.md](11_vector_tiles.md) |
| ⑥ 应用范例执行结果及测试情况 | [../README.md](../README.md) 第九节及各模块实测章节 |
| ⑦ 评价和改进意见 | [09_env_and_issues.md](09_env_and_issues.md)、[../README.md](../README.md) 第十四节 |
| ⑧ 用户使用说明 | [../README.md](../README.md) 第八节、[06_member_c_design_and_test.md](06_member_c_design_and_test.md) |

## 2. 分类索引

### 协作与需求
- [AI_COLLABORATION_PLAN.md](AI_COLLABORATION_PLAN.md) — 三人协作分工、里程碑与接口边界
- [01_requirements.md](01_requirements.md) — 需求分析、用例图、非功能需求与追溯矩阵
- [02_architecture.md](02_architecture.md) — 分层架构、技术选型与接口契约
- [03_data_dictionary.md](03_data_dictionary.md) — 数据分层、字段字典与自研结构规格

### 核心算法与功能模块
- [04_routing_detail.md](04_routing_detail.md) — 路网导航：Dijkstra / A* / ALT、分层图与 TSP 三算法对比
- [05_llm_evaluation.md](05_llm_evaluation.md) — 大模型能力横向评测与竞品分析（初稿）
- [06_member_c_design_and_test.md](06_member_c_design_and_test.md) — 日记、全文检索、Huffman / LZ77 压缩与 AIGC
- [07_recommend_query_detail.md](07_recommend_query_detail.md) — Top-K 推荐、Trie / 倒排多关键字查询与周边设施
- [11_vector_tiles.md](11_vector_tiles.md) — TSVT 矢量瓦片、层级策略与真实路网提取

### 界面与体验优化
- [12_splash_animation.md](12_splash_animation.md) — 开屏动画「AI 智算路网」分层与时间轴
- [13_app_settings.md](13_app_settings.md) — 个人中心设置与本机偏好
- [14_ui_redesign.md](14_ui_redesign.md) — 深海 → 极光主题与设计 token 体系
- [15_dark_mode.md](15_dark_mode.md) — 浅色柔化、深色模式与语义感知颜色换算
- [16_performance.md](16_performance.md) — 流式对话、回复缓存、瓦片 LRU（默认上限 3000 张）与启动提速
- [17_comment_reactions.md](17_comment_reactions.md) — 评论点赞、点踩与楼中楼回复
- [19_interaction_notifications.md](19_interaction_notifications.md) — 点赞/回复评论的站内私信通知

### 服务端、管理与运维
- [09_env_and_issues.md](09_env_and_issues.md) — 环境搭建与常见构建/运行问题记录
- [10_server_storage.md](10_server_storage.md) — SQLite + HTTP/JSON 服务端存储、部署与回滚
- [18_admin_console.md](18_admin_console.md) — Web 管理后台、Qt 控制台、封禁禁言与违禁词审计

## 3. 说明

- 编号 `08` 为历史预留空号，当前未单独拆分文档。
- 构建与目录整理说明：
  - `CMakeLists.txt` 采用 6 个静态库分层（`ts_core`、`ts_recommend_core`、`travel_diary_core` + 内部共享 Qt 库 `ts_ui_theme`、`ts_map_engine`、`ts_aigc`），消除主程序与单测间的重复编译；
  - 6 个非 `ctest` 手动探针/工具（`ts_bench`、`seed_users`、`stream_probe`、`anchor_probe`、`workbuddy_probe`、`remote_check`）标记为 `EXCLUDE_FROM_ALL`，按需通过 `cmake --build build --target <name>` 构建。
  - UI 公共辅助函数（`mixColor` / `clearLayoutItems`）统一收口到 `src/ui/app_theme.h`；AIGC 轮询等待与 MP4 下载落盘逻辑统一收口到 `src/aigc/aigc_animator.cpp`。
