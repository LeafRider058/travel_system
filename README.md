# 智游 · 基于大模型的个性化旅游系统

> 北京邮电大学 计算机学院《数据结构》课程大作业
> 课程周期：2026.9 —— 2027.1 ｜ 指导教师：张海旸

![C++](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt](https://img.shields.io/badge/Qt-6-green)
![CMake](https://img.shields.io/badge/CMake-3.20%2B-lightgrey)
![Tests](https://img.shields.io/badge/tests-149%20%2B%203282%20%2B%2070%20%2B%20all%20green-brightgreen)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-orange)

![一体化主窗口](docs/images/home.png)

---

## 一、项目简介

**travel_system（智游）** 是一个面向景区与校园场景的**个性化旅游系统**，围绕课程要求的「旅游前 — 旅游中 — 旅游后」三段闭环设计：

- **旅游前**：按热度、评分与个人兴趣推荐目的地（不完整排序取 Top-10，支持数据动态变化），并支持名称 / 类别 / 多关键字组合检索；
- **旅游中**：在景区或校园内部基于**真实路网**做单点导航与多点途经回路规划，支持最短距离、最短时间、步行 + 自行车 / 电瓶车混合最短时间三种策略；选中地点后可查询周边服务设施并按**路网距离**排序；
- **旅游后**：撰写与浏览旅游日记，支持按目的地检索、标题精确查找、正文全文检索、无损压缩存储，并可基于照片与文字描述通过 AIGC 生成旅游动画。

> **考核重点不是「把功能做出来」，而是自己设计数据结构、自己实现核心算法、并对多种算法做复杂度与实测对比。**
> 因此仓库中所有核心查询、排序、图算法、文本检索与压缩算法均为**手写实现**：`src/ds/` 与 `src/core/` 内**不使用** `std::sort`、`std::priority_queue`、`std::map`、`std::unordered_map`、`std::set`、`std::string::find` 等现成容器/算法顶替，核心查询均走索引（Trie / 倒排 / 哈希）而非线性遍历。红线清单见 [AGENTS.md](AGENTS.md) 与 [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md)。

### 当前状态（2026-12-05）

| 维度 | 状态 |
| :--- | :--- |
| 核心数据结构与算法库 | ✅ 8 个自研结构 + 20 余种算法，全部有单元测试与实测基准 |
| 桌面前端 | ✅ 一体化主窗口（左侧导航 + 六大页面 + 设置页）+ 2.84 s 开屏动画，可 `--module=` 直达单模块 |
| 地图渲染 | ✅ 自研矢量瓦片实时渲染（13–18 级）+ 卫星多层级金字塔 + 真实路网骨架提取 |
| 后端与持久化 | ✅ 服务器 SQLite + HTTP API（`http://47.93.87.66:8710`），断网自动回退本地文件 |
| 测试 | ✅ `ts_tests` **149**、`test_member_b` **3282**、`test_itinerary_agent`、`test_member_c` 6 组 + 10 项基准、`ts_theme_tests`、`test_llm_api`、`test_tile_cache`（CTest 共 8 项，另含 2 项服务端 Python 全栈回归） |
| 文档 | ✅ 19 份过程/设计文档（含协作规划与 [docs/README.md](docs/README.md) 总导航），覆盖课程要求的 8 项交付资料 |

---

## 二、课程要求与实现对照

课程任务书（《数据结构大作业》共 31 页）的核心约束与本仓库落地情况逐条对照如下。

### 2.1 数据规模硬性下限

| 数据维度 | 课程要求 | 本仓库实际 | 落地位置与校验方式 |
| :--- | :--- | :--- | :--- |
| 景区 / 校园总数 | **≥ 200 个** | **220 个内置站点**（100 景区 + 120 校园），另附 **471 条真实景点**目录用于推荐检索 | `Dataset::siteCount()`、`data/raw/attractions.csv`；`ts_tests` 断言 |
| 单站点建筑物 | **≥ 20 个** | **20 个**（校园：教学楼/实验楼/图书馆/宿舍/体育馆…；景区：游客中心/观景平台/索道站/码头…） | `src/storage/dataset.cpp`；`ts_tests` 断言 |
| 服务设施种类 | **≥ 10 种** | **10 类**（商店、饭店、洗手间、图书馆、食堂、超市、咖啡馆、医务室、快递站、停车场） | 同上 |
| 服务设施数量 | **≥ 50 个** | **52 个 / 站点** | 同上 |
| 内部道路图边数 | **≥ 200 条** | **348 条有向弧 / 站点**（174 条双向道路展开），**121 个节点** | 同上 |
| 系统用户数 | **≥ 10 人** | **12 个演示账号**（含兴趣画像、收藏、浏览历史） | `data/users/users.csv`；`test_member_b` 断言 |

> 站点内部图采用**有向图**建模（交叉口与建筑物为顶点），拥挤度 `c ∈ (0, 1]`、真实速度 `v = c × v₀`，并在 8:00 与 18:00 形成双峰以模拟高峰 / 平峰差异。除合成站点外，地图还支持从**高德纯路网图层提取真实道路骨架**，此时站点图直接来自真实街道（西湖站点可提取 899 节点 / 989 条有向边）。

### 2.2 八项文档资料对照

| 课程要求的资料 | 本仓库对应文档 |
| :--- | :--- |
| ① 软件开发任务描述 | [docs/01_requirements.md](docs/01_requirements.md) §1 背景与任务定义 |
| ② 功能需求说明和分析 | [docs/01_requirements.md](docs/01_requirements.md) §2–§4（用例图、用例描述、非功能需求、需求追溯矩阵） |
| ③ 总体方案设计说明 | [docs/02_architecture.md](docs/02_architecture.md)（开发环境、分层架构、模块划分、接口契约） |
| ④ 数据结构说明和数据字典 | [docs/03_data_dictionary.md](docs/03_data_dictionary.md)（字段字典、自研结构规格、内存实体关系） |
| ⑤ 各模块设计说明 | [docs/04_routing_detail.md](docs/04_routing_detail.md)、[docs/07_recommend_query_detail.md](docs/07_recommend_query_detail.md)、[docs/06_member_c_design_and_test.md](docs/06_member_c_design_and_test.md)、[docs/11_vector_tiles.md](docs/11_vector_tiles.md) |
| ⑥ 应用范例执行结果及测试情况 | 本文第九、十节 + `tests/` 五套测试 + 各设计文档的实测表 |
| ⑦ 评价和改进意见 | [docs/09_env_and_issues.md](docs/09_env_and_issues.md)（问题与改法记录）、本文第十四节 |
| ⑧ 用户使用说明 | 本文第八节「构建与运行」+ [docs/06_member_c_design_and_test.md](docs/06_member_c_design_and_test.md) 的用户手册章节 |

课程要求的最终交付物（`姓名1-姓名2-姓名3` 目录，含 `report.doc`、`run.exe`、`source_code/`、`document/`）由 `run.bat` 的自包含部署能力支撑：`build/bin/` 已用 `windeployqt` 部署完毕，整目录可直接作为 `run.exe` 交付。

---

## 三、功能概览

| 模块 | 功能点 | 核心算法（全部自研） |
| :--- | :--- | :--- |
| **旅游推荐** | 按热度 / 评分 / 个人兴趣推荐；不完整排序取 Top-10；支持数据动态更新 | 手写**最小堆 Top-K**（`O(N log K)`）、手写三数取中快排 / 归并全排序做三算法对比；**索引堆**支持 `O(log N)` 单点改分 |
| | 名称、类别、关键字多条件查询与二次筛选 | 手写 **Trie 前缀树** + **倒排索引（2-gram 求交）** + **链地址哈希表**；查询代价与候选总量无关 |
| **路线规划** | 单点最优路径（最短距离 / 最短时间） | 手写二叉堆优化的 **Dijkstra**、**A\***，以及 **ALT 地标下界**加速的 A\* |
| | 多交通工具混合最短时间（校园：步行 + 自行车；景区：步行 + 电瓶车） | **分层图 / 状态扩展最短路** |
| | 多点途经回路（起点 → 多目标 → 起点） | **回溯 + 分支限界**、**状压 DP（Held-Karp）**、**最近邻 + 2-opt** 三算法对比 |
| **场所查询** | 指定范围内设施按**真实路网距离**排序（禁止直线距离）、类别过滤、按类别名查找 | **带半径剪枝的 Early-Exit Dijkstra**（一次单源替代逐点查询）+ 手写堆排序 |
| **旅游日记** | 发布图文 / 视频日记；浏览量计热度；支持评分与推荐 | 手写**动态扩容哈希表**、手写**跳表**（精确标题查找双算法对比） |
| | 按目的地查询、按标题精确查找、按正文全文检索 | **KMP / Boyer-Moore-Horspool / AC 自动机** + 双字 Bi-gram 分词倒排索引 |
| | 日记文本压缩存储 | **Huffman**（最优前缀码）与 **LZ77**（滑动窗口）压缩率与编解码耗时对比 |
| **AIGC 动画** | 由照片 + 文字描述生成分镜文案、风格化图像与短视频 | 大模型 API（17 家提供商协议）+ FFmpeg 合成，无 Key 时离线降级 |
| **地图渲染** | 平面图矢量绘制、卫星影像金字塔、真实路网提取 | 自研 **TSVT 矢量瓦片**（varint + zigzag 增量编码）、**Zhang-Suen 细化 + Douglas-Peucker + 最大连通分量** 路网提取 |

![景点推荐与检索](docs/images/recommend.png)

---

## 四、技术栈与架构

| 层次 | 技术选型 | 实际使用情况 |
| :--- | :--- | :--- |
| 语言与标准 | C++17 | 全仓库统一，UTF-8 无 BOM，4 空格缩进，行宽 100 |
| 构建系统 | CMake ≥ 3.20 + Ninja | 6 个静态库（3 个纯 C++ 核心库 + 3 个内部 Qt 共享库）+ 9 个默认可执行目标（1 个 Qt GUI + 8 个 CTest 单测）+ 6 个按需 `EXCLUDE_FROM_ALL` 探针/工具 |
| 图形界面 | Qt 6（Widgets + QGraphicsView 矢量绘制） | 一体化主窗口六大页面 + 开屏动画 + 设置页；另支持 `--module=route|memberb|diary` 直达单模块 |
| 网络请求 | Qt Network（`QNetworkAccessManager`） | 自建存储接口（HTTP/JSON）与 AIGC 调用共用，**不依赖 libcurl**；同步等待仅在用户点击后发生，8 秒超时 |
| JSON 解析 | Qt JSON（`QJsonDocument`） | 请求体与响应解析，**不引入第三方 JSON 库** |
| 媒体合成 | FFmpeg（命令行调用，可选） | 存在 `ffmpeg` 时合成 MP4，缺失则导出 PNG 帧序列 |
| 持久化 | 服务器 SQLite 3 + HTTP/JSON（`server/`），本地 CSV / `.tdat` 作离线回退 | 账号、画像、收藏、足迹、日记落服务器；景点与路网随客户端分发 |
| 数据采集 | Python 3 标准库 | `urllib` + 手写正则解析，**不依赖 requests / bs4 / pandas** |
| 版本管理 | Git + Gitee | `master` 主干，Conventional Commits，按模块拆分提交 |

**分层架构**：

```text
+----------------------------------------------------------------------------------+
|                      表现层 (Qt 6 Widgets / QGraphicsView)                       |
|  首页概览 · 推荐检索(B) · 实景地图与导航(A) · 日记与 AIGC(C) · AI 对话 · 个人中心  |
+----------------------------------------------------------------------------------+
|                          业务服务层 (C++ Service)                                |
|   RouteService(A) | NearbyService(B) | UserService(B) | DiaryService(C)          |
+----------------------------------------------------------------------------------+
|                          核心算法层 (Core Algorithms)                            |
|   ShortestPathSolver: Dijkstra / A* / ALT 地标下界               (A)             |
|   MultiModalSolver: 分层图最短路   TspPlanner: 分支限界/状压DP/2-opt (A)         |
|   RecommendEngine: Top-K 三算法   PoiQueryEngine: Trie+倒排+哈希   (B)           |
|   TextSearch: KMP/BMH/AC + 倒排   Compression: Huffman/LZ77       (C)            |
|   MapRoadExtractor: 细化/DP/连通分量    VectorTile: TSVT 编解码    (A)           |
+----------------------------------------------------------------------------------+
|                   自研数据结构层 (全部手写，不依赖 STL 容器)                      |
|   ArrayList | BinaryHeap | MinHeap 局部排序 Top-K | IndexedTopK                  |
|   DirectedGraph(链式邻接表) | HashTable(FNV-1a 链地址) | SkipList | Trie(字节级)   |
+----------------------------------------------------------------------------------+
|                        数据与持久化层 (Storage & External)                       |
|  471 条真实景点 CSV | 220 站点生成器 | 12 用户 CSV | .tdat 日记归档              |
|  服务器 SQLite（账号/画像/收藏/足迹/日记）| 大模型 HTTP API | 高德瓦片服务        |
+----------------------------------------------------------------------------------+
```

> **为什么这样分层**：核心算法层与 Qt 完全解耦（`travel_diary_core` / `ts_core` / `ts_recommend_core` 均为纯 C++ 静态库），因此算法可以在命令行下被单元测试与基准测试直接驱动，无需启动 GUI —— 这也是本项目能给出可复现实测数据的前提。

---

## 五、算法设计与实测对比

本节汇总三大模块的算法选型与实测结论，详细伪码、复杂度推导与完整数据表见各设计文档。

### 5.1 最短路：Dijkstra → A\* → ALT 地标下界

系统提供同一接口下的三种实现，代价完全一致（单元测试对全图每个起点比对 `lowerBound ≤ dijkstra`，80 组查询 × 121 节点全部通过）。

| 站点 | 度量 | Dijkstra (μs) | A\* (μs) | A\* + 地标 (μs) | 出堆数 D/A/L | 加速比 A\* | 加速比 地标 |
| :--- | :--- | ---: | ---: | ---: | :---: | ---: | ---: |
| 西湖 | 距离 | 3.05 | 1.61 | 1.50 | 58/15/8 | 1.90× | 2.03× |
| 西湖 | 时间 | 11.07 | 9.31 | 7.08 | 60/47/27 | 1.19× | **1.56×** |
| 峨眉山·东区 | 距离 | 3.12 | 1.72 | 1.53 | 61/17/8 | 1.81× | 2.04× |
| 婺源·南校区 | 时间 | 11.21 | 9.43 | 7.58 | 63/51/32 | 1.19× | 1.48× |
| 厦门大学·南校区 | 距离 | 3.52 | 2.08 | 1.55 | 60/19/9 | 1.70× | 2.27× |

*（5 个站点 × 2 种度量 × 各 300 次随机查询；地标默认 8 个，121 节点建表约 0.26 ms，之后所有查询共用）*

关键收益：**时间度量下出堆节点从 47–51 降到 27–32，加速比由 1.19× 提升到 1.46–1.57×**。乐观权重的设计使下界对任意时刻都成立，**不需要因时间轴滑动而重建表**。

### 5.2 混合交通：分层图

状态 = (节点, 交通层)，层 0 慢行（步行），层 1 快行（自行车 / 电瓶车），同层沿边代价为该层实际通行时间，跨层代价为换乘惩罚。西湖站点「停车场 → 观景平台」实测：

| 时刻 | 拥挤权重 | 纯步行 | 混合交通 | 提速 |
| :--- | ---: | ---: | ---: | ---: |
| 03:00 | 0.000 | 294.9 s | 179.1 s | 39.3% |
| 08:00 | 1.000 | 415.9 s | 258.8 s | 37.8% |
| 12:00 | 0.001 | 295.1 s | 179.1 s | 39.3% |

早晚高峰把同一条路径的通行时间拉长了 **41%**，而混合交通方案始终优于纯步行 —— 说明分层图确实在利用「绕行换速度」的机会。

### 5.3 多点回路：三种算法

**度量空间**（真实路网，满足三角不等式）：

| k | 分支限界 | Held-Karp | 最近邻 + 2-opt | 最优值 |
| :---: | ---: | ---: | ---: | ---: |
| 5 | 18.1 μs / 147 结点 | 5.1 μs | 1.0 μs | 2352.8 m |
| 9 | 1547.6 μs / 2735 | 189.2 μs | 2.2 μs | 2660.6 m |
| 13 | 315602.5 μs / 309937 | 4734.4 μs | 3.3 μs | 3347.4 m |

**非对称有向图**（60 结点随机单行路网，破坏三角不等式）：

| k | 分支限界 | Held-Karp | 2-opt | 2-opt 差距 |
| :---: | ---: | ---: | ---: | ---: |
| 6 | 16.7 μs | 6.0 μs | 1.0 μs | +15.92% |
| 10 | 4413.4 μs | 231.0 μs | 2.7 μs | +20.29% |
| 12 | 34846.8 μs | 1313.2 μs | 2.9 μs | +20.12% |

结论：① `k ≤ 10` 分支限界与 Held-Karp 同量级，`k` 增大后 `O(2^k·k²)` 明显优于超指数增长（k=12 相差 26×，k=13 相差 67×），但 Held-Karp 空间随 k 指数增长，`k > 18` 不可行；② 启发式快 3–4 个数量级，但质量依赖实例结构（度量实例 0% 差距、非对称实例 15%–31%）；③ 工程取舍为 **UI 默认分支限界（k ≤ 12 毫秒级且保证最优），超过 12 个途经点自动切 2-opt 并提示近似解**。

> **踩坑记录**：经典 2-opt 增量公式 `Δ = d[a][c] + d[b][e] − d[a][b] − d[c][e]` **只在对称矩阵下成立**。本项目代价矩阵可能非对称（单行道、时变拥挤度），沿用该公式会算出「比最优解还低」甚至为负的结果（实测 k=6 时为 −193402）。修正为**每次试探反转后整体重估回路代价**，不优则回滚。

### 5.4 Top-K 推荐：三种排序策略对比

课程明确要求「用户只看前 10，不能完全排序」。三种实现在同一接口下对比：

| 数据集 | 算法 | 比较次数 | 耗时 (μs) |
| :--- | :--- | ---: | ---: |
| 真实景点 471 | 最小堆局部排序 Top-K | 529 | 20.2 |
| 合成 5 000 | 最小堆局部排序 | 5 284 | 407.0 |
| 合成 5 000 | 快速排序全排序 | 30 438 | 727.0 |
| 合成 5 000 | 归并排序全排序 | 55 014 | 753.0 |
| 合成 50 000 | 最小堆局部排序 | 50 362 | 3 879.0 |
| 合成 50 000 | 快速排序全排序 | 383 672 | 8 133.0 |

三者 Top-10 结果完全一致（`crossCheck = 0`），但最小堆的比较次数只有全排序的 **1/7.6**，且不随 N 线性爆炸。动态更新走**索引堆 + 哈希槽位**：改一个分数 `O(log N)`，取 Top-K `O(k log N)`，无需重排全表。

### 5.5 多关键字查询：索引与线性扫描

| 候选量 | 方式 | 扫描数 | 耗时 (μs) | 命中 |
| ---: | :--- | ---: | ---: | ---: |
| 459 | 索引查询 | **0** | 5.0 | 36 |
| 459 | 线性扫描（对照） | 459 | 9.0 | 36 |
| 5 000 | 索引查询 | **0** | 117.0 | 385 |
| 50 000 | 索引查询 | **0** | 1 149.0 | 3 847 |
| 50 000 | 线性扫描（对照） | 50 000 | 1 394.0 | 3 847 |

**索引路径扫描数恒为 0**（走倒排表求交，代价只与 posting 长度相关），这正是课程「查询不得退化为 O(n)」的直接证据。Trie 前缀联想在 5 万条命中下仍为 0.012–0.056 μs。

### 5.6 日记：检索与压缩

| 任务 | 算法 | 规模 | 耗时 | 结果 |
| :--- | :--- | :--- | ---: | :--- |
| 精确标题查找 | 自研哈希表 | 2 000 篇 × 2 000 次 | 0.31 ms | 命中 2 000/2 000 |
| 精确标题查找 | 自研跳表 | 同上 | 0.66 ms | 命中 2 000/2 000 |
| Top-10 推荐 | 最小堆局部排序 | 5 000 篇取前 10 | 0.05 ms | Top1 热度 9 998 |
| Top-10 推荐 | 快速排序全排序 | 5 000 篇全排 | 1.81 ms | 同上 |
| 全文检索「银杏 摄影」 | 倒排索引 | 800 篇 | 0.19 ms | 命中 48 篇 |
| 全文检索 | KMP 顺序匹配 | 800 篇 | 0.73 ms | 命中 48 篇 |
| 全文检索 | Boyer-Moore-Horspool | 800 篇 | 0.37 ms | 命中 48 篇 |
| 全文检索 | AC 自动机 | 800 篇 | 1.55 ms | 命中 48 篇 |
| 无损压缩 | Huffman | 16 490 B 文本 | 0.26 ms | 11 915 B（72.3%，校验 PASS） |
| 无损压缩 | LZ77 | 16 490 B 文本 | 0.13 ms | 1 016 B（6.2%，校验 PASS） |

四种检索算法结果完全一致（均 48 篇），但**倒排索引比逐个 KMP 快约 4 倍**，且优势随关键词数量与日记数量放大；AC 自动机在关键词数少时不占优，是「多模式」场景（一次扫描匹配十几关键词）的正确选择。

---

## 六、地图渲染（旅游中的关键一环）

平面地图经历了一次完整重构：早期实现按站点下载一遍 256 px 栅格瓦片，放大只是双线性拉伸，必然像素化。现在改为**运行时生成矢量瓦片**：

1. **TSVT v1 自研二进制格式**：magic `TSVT`，extent 4096，varint + zigzag 增量坐标，分层存储（道路 / 建筑 / 水面 / 注记），单瓦片通常几 KB；
2. **按需生成**：`TileSource::buildTile()` 从内存中的 `DirectedGraph` 直接生成，按 `chooseTileZoom()` 推导 13–18 级，内存 LRU + 磁盘缓存；
3. **屏幕恒定的线宽与字号**：`px(scenePx) = scenePx / viewScale`，缩放时道路不膨胀、字号不变化；
4. **注记自动避让**：按 rank 升序贪心放置，标签不重叠；
5. **卫星影像金字塔**：`layoutRasterGrid()` 按可见矩形决定 `spanX/spanY`（≤10×8）、`mpp = metersPerPixel(lat, zoom)`，缩放时换级而非拉伸；
6. **真实路网提取**：从高德纯路网图层（透明底 + 彩色道路）依次做 Alpha 掩码 + 局部路宽估计 → 形态学闭运算 → **Zhang-Suen 细化** → 路口聚类 + 骨架链追踪 + **Douglas-Peucker** → **BFS 最大连通分量**，最后在真实路口挂载 POI，得到「100% 贴合实地街道」的有向图。

![实景地图与导航](docs/images/routing.png)

> 修复过程中踩过的典型坑：①矢量场景坐标是 `(x, -y)`，与栅格坐标系的 `(0,0,W,H)` 混用会让世界矩形膨胀一倍、几何被推至视野外（表现为「地图全白、只剩圆点」）；②占位图判据（低唯一色数 + 高主色占比）对**路网层误杀**——路网层本就大片透明，被当成占位图丢弃后拼图永远凑不满，真实路网提取再也不触发；③`RouteService::graph_` 是成员对象，切站点时原地重建**指针不变**，缓存失效必须额外带 `graphKey`。

---

## 七、仓库目录结构

```text
travel_system/
├── CMakeLists.txt                    # 顶层构建脚本（6 个静态库 + 9 个默认目标 + 6 个按需探针/工具）
├── run.bat / run.sh                  # 一键运行（Windows / Git Bash·Linux·macOS）
├── 启动智游系统.vbs                   # 无黑窗静默启动器
├── 启动管理员前后端.bat                # 一键启动服务端、Web 社区/后台与桌面客户端
├── 智游·个性化旅游系统.lnk            # Windows 快捷方式（构建时自动生成，不入库）
├── server/                           # 服务器存储端与 Web 前端（Python 3 标准库 + SQLite）
│   ├── server.py                     # HTTP/JSON 接口 + Token 鉴权 + 库表读写
│   ├── schema.sql                    # 建表脚本（WAL、外键、级联删除）
│   ├── travel-system.service         # systemd 单元（开机自启、崩溃重启）
│   ├── deploy.sh                     # 一键部署（上传 + 安装 + 重启 + 健康自检）
│   └── web/                          # 官网首页、旅友社区（community）与管理员后台（admin）
├── config/
│   ├── server.json                   # 服务器地址（--server > 环境变量 > 本文件 > 默认值）
│   └── workbuddy.example.json        # WorkBuddy 本机桥接示例配置
├── resources/                        # 应用图标、Windows 资源与 workbuddy.qrc
├── AGENTS.md                         # 仓库级编码规范与自研红线（AI 与人工共用）
├── docs/
│   ├── README.md                     # 文档总导航索引
│   ├── images/                       # README 截图
│   ├── AI_COLLABORATION_PLAN.md      # 三人协作规划：分工、里程碑、文档矩阵
│   ├── 01_requirements.md            # 需求分析与用例图
│   ├── 02_architecture.md            # 总体方案设计与接口契约
│   ├── 03_data_dictionary.md         # 数据结构说明与数据字典
│   ├── 04_routing_detail.md          # 路网导航设计与算法对比
│   ├── 05_llm_evaluation.md          # 大模型横向评测与竞品优势
│   ├── 06_member_c_design_and_test.md# 日记 / 检索 / 压缩 / AIGC
│   ├── 07_recommend_query_detail.md  # 推荐 / 查询 / 周边
│   ├── 09_env_and_issues.md          # 环境搭建与问题记录
│   ├── 10_server_storage.md          # 服务器存储：方案、表结构、部署、回滚
│   ├── 11_vector_tiles.md            # 矢量瓦片与地图渲染
│   ├── 12_splash_animation.md        # 开屏动画「AI 智算路网」：分层、时间轴、启动策略
│   ├── 13_app_settings.md            # 设置页与本机偏好：开屏三档、界面缩放、快捷键
│   ├── 14_ui_redesign.md             # 界面视觉重设计：深海 → 极光主题与 token 体系
│   ├── 15_dark_mode.md               # 双主题：浅色柔化、深色模式与语义感知颜色换算
│   ├── 16_performance.md             # 响应性优化：流式对话、瓦片治理、启动提速
│   ├── 17_comment_reactions.md       # 评论点赞点踩与楼中楼回复：锚点伪按钮、一人一票
│   ├── 18_admin_console.md           # 管理员模式：Web 后台 + Qt 控制台 + 治理 API
│   └── 19_interaction_notifications.md # 点赞/回复评论后的站内私信通知
├── data/
│   ├── README.md                     # 字段字典、来源与许可、复现命令
│   ├── raw/                          # 景点数据三阶段产物：SPARQL → 富化 → CSV（471 行）
│   ├── diaries.tdat                   # 日记归档（离线回退用）
│   └── users/users.csv               # 12 个演示账号（仅存摘要）
├── scripts/
│   ├── crawler/                      # 数据采集与自检（Python 3，无第三方依赖）
│   ├── create_root_shortcut.ps1      # 构建后生成根目录快捷方式
│   └── start_workbuddy_bridge.bat    # 手动启动 WorkBuddy 桥接脚本
├── tools/
│   ├── seed_users.cpp                # 生成初始多用户数据集（按需构建）
│   ├── remote_check.cpp              # 服务器存储端到端自检（按需构建）
│   ├── fake_llm_server.py            # 本地流式 LLM 假服务
│   └── workbuddy_bridge.mjs          # WorkBuddy 本机反向代理桥接脚本
├── include/                          # 公共头文件（契约层，改动需三人同步）
│   └── common/  ds/  core/  services/  storage/  aigc/  ui/
├── src/                              # 与 include/ 对应的实现
│   ├── ds/ core/ services/ storage/ aigc/
│   └── ui/                           # 主窗口、地图、矢量瓦片、日记、登录、个人中心、开屏动画、设置
└── tests/                            # 单元测试、探针与基准
    ├── test_core.cpp                 # 成员 A：图与路网算法
    ├── test_member_b.cpp             # 成员 B：推荐/查询/周边/多用户
    ├── test_member_c.cpp             # 成员 C：检索/压缩/日记
    ├── test_itinerary_agent.cpp      # 可执行行程 Agent（OPTW 求解器 + 约束解析）
    ├── test_theme.cpp                # 双主题语义颜色换算
    ├── test_llm_api.cpp              # 17 家大模型提供商协议
    ├── test_tile_cache.cpp           # 瓦片磁盘缓存 LRU 淘汰
    ├── test_vector_tile.cpp          # 矢量瓦片编解码、层级推导、样式单调性
    ├── test_admin_backend.py         # 管理后台与平台全栈回归（11 项）
    ├── test_notifications.py         # 点赞/回复站内私信通知（24 项）
    ├── bench_routing.cpp             # 批量路网基准（EXCLUDE_FROM_ALL）
    └── *_probe.cpp                   # 手动验收探针：stream / anchor / workbuddy（EXCLUDE_FROM_ALL）
```

代码规模：`src` + `include` + `tests` + `tools` + `server` 共 **103 个源文件、约 36 000 行**。

---

## 八、构建与运行

> 以下命令在 **Windows 11 + Qt 6.11.1 (mingw_64) + MinGW-w64 GCC 13.1 + CMake 3.30 + Ninja** 下逐条验证通过，Linux + GCC 11+ 同样适用。

### 8.1 环境依赖

| 依赖 | 版本要求 | 说明 |
| :--- | :--- | :--- |
| 编译器 | GCC 11+ / MSVC 2022 / Clang 14+ | 需支持 C++17 |
| CMake | ≥ 3.20 | 推荐 ≥ 3.30 |
| Qt | 6.2+（Widgets / Gui / Core / Network） | **可选**：未安装时自动跳过 GUI 目标，核心库与测试照常构建 |
| Ninja | 任意 | 也可用 MinGW Makefiles |
| Python | 3.9+（仅数据脚本与服务端） | 只用标准库，无需 pip |

> **重要**：Windows 下编译 Qt 程序必须使用**与 Qt 同一套 MinGW 工具链**。用其他版本的 g++ 链接 Qt6 会报 `undefined reference to '__imp___argc'`（`libQt6EntryPoint.a` 不兼容）。

### 8.2 编译

```bash
git clone https://gitee.com/chen-yexiang/travel_system.git
cd travel_system

# 仅构建核心库与测试（无需 Qt）
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTS_BUILD_GUI=OFF
cmake --build build

# 完整构建（含 Qt 界面），Qt 路径按本机实际位置填写
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64" \
      -DCMAKE_CXX_COMPILER="D:/Qt/Tools/mingw1310_64/bin/g++.exe"
cmake --build build
```

### 8.3 一键运行（推荐）

无需深入 `build/bin/`，也不需要手动配置 PATH：

| 场景 | 文件 / 命令 | 效果 |
| :--- | :--- | :--- |
| Windows 快捷方式（最推荐） | 双击 `智游·个性化旅游系统.lnk` | 带应用图标，零黑窗直启一体化桌面端 |
| Windows 无黑窗启动器 | 双击 `启动智游系统.vbs` | 静默启动；未编译时自动完成构建 |
| Windows 脚本 | `run.bat` / `run.bat memberb` / `run.bat --module=memberb` | 一体化界面或透传参数直达指定模块 |
| Git Bash / Linux / macOS | `./run.sh` / `./run.sh memberb` | 同上 |

脚本做三件事：① `build/bin/travel_system.exe` 不存在时自动定位工具链并完成一次 Release 构建；② 以仓库根目录为工作目录启动，保证相对路径读到 `data/`；③ 只在本进程内调整环境变量，**不改系统设置、不需管理员权限**。

> `CMakeLists.txt` 会在 GUI 目标构建后自动调用 `windeployqt`，把 Qt 运行时、平台插件（`platforms/qwindows.dll`）、图像与 TLS 插件、MinGW 运行时（`libgcc_s_seh-1.dll` 等）拷进 `build/bin/`，因此该目录是**自包含**的，可直接作为课程要求的 `run.exe` 交付物。

### 8.4 手动运行

```bash
# 五套测试
./build/bin/ts_tests.exe          # 成员 A：图与路网算法，149 项断言
./build/bin/test_member_b.exe     # 成员 B：推荐/查询/周边/多用户，3 282 项断言 + 基准
./build/bin/test_member_c.exe     # 成员 C：检索/压缩/日记，5 组 + 10 项实测基准
./build/bin/test_vector_tile.exe  # 矢量瓦片与地图质量函数，75 项断言
./build/bin/test_llm_api.exe      # 17 家大模型提供商协议
./build/bin/ts_bench.exe          # 成员 A：批量路网基准，输出 CSV

# 桌面端
./build/bin/travel_system.exe                     # 默认仅首次启动播 2.84s 开屏，之后直入登录页（可「先逛逛」）
./build/bin/travel_system.exe --no-splash         # 本次跳过开屏
./build/bin/travel_system.exe --splash            # 本次强制播放（不消耗「首次启动」机会）
./build/bin/travel_system.exe --reset-splash      # 清除「已播放」，下次按首次启动处理
./build/bin/travel_system.exe --module=route      # 直达实景地图与导航
./build/bin/travel_system.exe --module=memberb    # 直达推荐 / 查询 / 周边 / 多用户（4 Tab）
./build/bin/travel_system.exe --module=diary      # 直达日记社区 / 压缩 / AIGC

# 自动化验收与截图
./build/bin/travel_system.exe --module=route --demo --shot ui.png      # 自动规划示例路径并截图
./build/bin/travel_system.exe --module=memberb --demo --shot-dir shots/ # 依次驱动 4 个 Tab 截图
./build/bin/travel_system.exe --module=route --layer sat --zoom-steps 6 # 卫星图并连续放大 6 档
./build/bin/travel_system.exe --module=route --focus "西湖,30.2528,120.1415"  # 按真实坐标定位景点

# 登录 / 个人中心
./build/bin/travel_system.exe --auth=register --shot reg.png          # 停在注册标签
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --page=5        # 登录并直达个人中心（含自定义头像）
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --page=6        # 直达「设置」：开屏策略 / 界面缩放 / 快捷键
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --remember      # 记住账号，下次自动登录
./build/bin/travel_system.exe --forget-login                          # 清除免登录令牌

# 地区筛选
./build/bin/travel_system.exe --page=1 --region=浙江省                 # 推荐只保留浙江（省 → 市 两级）
./build/bin/travel_system.exe --page=1 --region=浙江省/杭州市           # 精确到市
./build/bin/travel_system.exe --module=route --region=杭州市            # 实景地图按城市收窄园区

# 服务器存储自检
./build/bin/remote_check.exe --server=http://47.93.87.66:8710         # 注册 → 画像 → 日记 → 回读
```

### 8.5 服务器存储

账号、画像、收藏、足迹与日记默认走 `http://47.93.87.66:8710`。地址优先级：
`--server=<url>` > 环境变量 `TS_SERVER_URL` > `config/server.json` > 编译期默认值。

```bash
./build/bin/travel_system.exe --module=memberb                                  # 连默认服务器
./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:8799     # 连本地服务端
TS_SERVER_URL=http://127.0.0.1:9 ./build/bin/travel_system.exe --module=diary   # 强制纯本地模式

python server/server.py --host 127.0.0.1 --port 8799 --db /tmp/travel.db        # 本机起一个服务端
```

服务器不可用时自动回退 `data/users/users.csv` 与 `data/diaries.tdat`，界面不阻塞。部署、表结构、迁移与回滚见 [docs/10_server_storage.md](docs/10_server_storage.md)。

### 8.6 开屏动画与本机设置

![开屏动画「AI 智算路网」](docs/images/splash.png)

启动时先播 2.84 s 的开屏「AI 智算路网」：扫描波自西向东点亮 15 个城市节点，AI 先铺出两条虚线备选路线，再收束成一条发光主干线（昆明 → 成都 → 兰州 → 西安 → 郑州 → 武汉 → 杭州 → 北京），光标沿线跑到终点后整体上移淡出，无缝露出登录页。它是一个**全自绘的 `QWidget`**（`src/ui/splash_screen.cpp`），不依赖任何图片资源，点击窗口或按 `Esc` 可跳过；`--shot` / `--demo` / `--module=*` 三种模式默认不播开屏，避免验收截图拍到它。

默认策略是**仅首次启动播放**。个人中心右上角「设置」（未登录时是登录卡片底部的「本机设置」）里可以改：

| 设置项 | 可选值 | 说明 |
| :--- | :--- | :--- |
| 开屏动画 | 仅首次启动（默认）/ 每次启动 / 不播放 | 「预览一次」立即重播且不消耗首次机会；「重置为首次启动」清掉已播标记 |
| 界面缩放 | 90% / 100%（默认）/ 110% | 整窗等比缩放，字号、间距、图标一起变，重启生效（可一键重启） |
| 快捷键 | 只读 | `Ctrl+1…6` 切页，`Ctrl+P` 打开设置，`Esc` 跳过开屏 |
| 记住登录状态 | 勾选 / 取消 | 与登录页「记住账号」共用同一偏好与令牌 |
| 账户数据位置 | 只读 | 显示 `users.csv` 与 `avatars/` 绝对路径，可一键打开目录 |

设置页右上角徽标显示**本次实际走的数据源**（绿「服务器数据」/ 蓝「本机数据」）——配了服务器却断网时程序回退本地 CSV，徽标随之变蓝。偏好存 `QSettings`（`TravelAI` / `ZhiYou`，键 `app/splash/*`、`app/ui/scale`），**跟机器走、不跟账号走**，换人登录或服务器不可用都不受影响。设计与踩坑见 [docs/12_splash_animation.md](docs/12_splash_animation.md)、[docs/13_app_settings.md](docs/13_app_settings.md)。

![个人中心 · 设置](docs/images/settings.png)

个人中心头像支持**自定义**：点头像或「更换」选图，系统居中裁成正方形缩放到 256×256 后存 `data/users/avatars/u<uid>.png`，界面圆形显示、缺失时回退「首字母头像」；「恢复默认」删除该 PNG。头像按 uid 存本机文件而**不写进 `users.csv`**，因为服务器模式下启动会用服务端画像整体重建内存用户表，账号表里的额外列会被覆盖。

### 8.7 数据准备与 AIGC 配置

```bash
python scripts/crawler/fetch_attractions.py build   # 离线由 JSON 重建 CSV（秒级、结果确定）
python scripts/crawler/validate_data.py             # 数据自检（编码/条数/去重/坐标/字段）
./build/bin/seed_users.exe data/users/users.csv     # 重建 12 个演示账号（口令 demo1234）
```

AIGC 需要大模型 API Key，**严禁硬编码或提交进仓库**，请通过环境变量注入（按提供商区分，
带基址覆盖的三个可直接指向自建/中转服务，常用于验收）：

```bash
export OPENAI_API_KEY="sk-..."                        # 指向 OpenAI
export OPENAI_BASE_URL="http://127.0.0.1:18080"        # 可选：覆盖接口基址（本地假服务、中转均可）
export GEMINI_API_KEY="..." GEMINI_BASE_URL="..."      # 或 Anthropic / DeepSeek / Kimi / 智谱 / 通义 …
```

也可使用被 `.gitignore` 忽略的 `config/secrets.json`（键 `provider` / `api_key` / `api_base_url` / `chat_model`），
它优先于环境变量。未配置 Key 时 AI 对话会在界面内提示「缺少密钥」并引导打开密钥面板，
日记 AIGC 自动降级为**离线分镜模板**，界面与测试仍可完整运行。

**WorkBuddy 本机免 Key 一键接入（零依赖，开箱即用）：**

任何下载并运行本程序的开发者或用户，只要本机已安装并登录 WorkBuddy 桌面端，即可直接在 **AI 聊天** 或 **AIGC 动画** 的下拉菜单中选择「本机 WorkBuddy 接入层」，程序会自动完成拉起反代与模型列表拉取：

- **无需 API Key、无需手动开终端、无需单独安装 Node.js**：接入层脚本 `workbuddy_bridge.mjs` 已通过 Qt 资源内嵌进可执行文件（并随构建部署至 `build/bin/tools/`）；未检测到 Node.js 18+ 时，会自动复用 WorkBuddy 桌面端自带的 Electron 运行时（`ELECTRON_RUN_AS_NODE=1`）静默无黑框启动。
- **跨机器自动发现**：Windows 支持从运行中进程、标准安装路径与卸载注册表自动定位任意盘符下的 WorkBuddy 客户端；macOS / Linux 同步覆盖标准安装目录，并支持通过 `config/workbuddy.json`（参考 `config/workbuddy.example.json`）或环境变量 `WORKBUDDY_APP_EXECUTABLE` / `WORKBUDDY_AUTH_FILE` / `WORKBUDDY_NODE_EXE` / `WORKBUDDY_BRIDGE_PORT` 覆盖。
- **严格本机安全边界**：反代仅绑定回环地址 `127.0.0.1`（拒绝非回环监听），对 WorkBuddy 安装目录与用户凭据文件严格只读，绝不硬编码或提交任何令牌。

> 演示口令统一为 `demo1234`，CSV 中只保存「FNV-1a 1024 轮 + 每用户独立盐」的摘要，**不存明文**。

### 8.8 响应性：流式对话与启动计时

AI 对话走**流式**（SSE 增量上屏），回复边到边显示；生成中发送按钮变红色「停止 ■」，
随时可中断且**已生成的内容保留**。同一提问重复发起命中本地 LRU 回复缓存，徽标显示
「本地缓存（零计费）」；429 / 5xx / 网络层失败自动指数退避重试 2 次，徽标追加「重试 N 次」。
生成期间界面完全可操作（拖动窗口、切页面都不卡）。

启动链路分段计时默认关闭，需要时设一个环境变量即可拿到每段毫秒数：

```bash
TRAVEL_TRACE_STARTUP=1 ./build/bin/travel_system.exe --no-splash   # 冷启动分段耗时
```

实测冷启动（到首屏可操作）由 1654 ms 降到约 985 ms：启动只建首屏必须的两页，
其余四页在首屏稳定后逐页预热（页间让出事件循环），因此「点哪页都是秒开」。
瓦片磁盘缓存加了 LRU 淘汰（上限 8000 张，超出删到 70%），不再无限增长。
设计、五轮对照实验与踩坑见 [docs/16_performance.md](docs/16_performance.md)。

### 8.9 游记点评的点赞、点踩与回复

日记详情里的每条游客点评下方都有 **👍 / 👎 / 回复** 三个小按钮：

- **一人一票**：再点同向即取消，点反向自动撤掉另一票（赞踩互斥）；未选账号时提示先登录；
- **回复**：点「回复」后输入框上方出现「正在回复 @某人」，可随时取消；回复挂在主评下形成一层楼中楼，
  且**不参与打分**（只有顶层点评计入均分）；
- **计数与「我投过什么票」都持久化**：离线存进 `data/diaries.tdat`（归档升到 v4，旧 v3 文件仍可读、自动补评论 id），
  联网读写服务器 `comment_reactions` 表。
- **互动通知**：有人赞了/回复了你的点评，你的「旅友私信」会收到一条 `🔔` 通知（发送者就是那个人，
  可以直接回话）；点踩不通知，反复取消再赞 1 小时内只提醒一次。详见
  [docs/19_interaction_notifications.md](docs/19_interaction_notifications.md)。

界面用的是「富文本锚点当按钮」：href 的生成与解析共用 `include/ui/comment_action.h` 一份协议，
探针 `build/bin/anchor_probe.exe` 同时验证「锚点可点」和「点完能解读」（19 项）。
设计、五个坑与服务端迁移见 [docs/17_comment_reactions.md](docs/17_comment_reactions.md)。

---

## 九、测试与验证

```bash
ctest --test-dir build --output-on-failure   # 一次跑完 8 个 CTest 目标
```

| 目标 | 覆盖内容 | 结果 |
| :--- | :--- | :--- |
| `ts_tests` | 有向图 / 最短路 / A\* / ALT 下界 / 分层图 / TSP 三算法 / 权限模型 | **149 passed, 0 failed** |
| `test_member_b` | Trie / 倒排 / 哈希 / Top-K 三算法 / 周边查询 / 多用户 / 真实景点导入 | **3 282 项通过，0 失败** |
| `test_member_c` | 哈希表、跳表、KMP / BMH / AC、Huffman / LZ77、日记服务端到端、评论点赞点踩与楼中楼持久化（自带计数器，Release 下同样有效） | 6 组 PASS + 10 项基准 |
| `test_vector_tile` | TSVT 编解码往返、非法输入、层级推导、样式单调性、`graphKey` 缓存失效、拼图原点对齐、跨瓦片长边道路、路网提取（闭合环路 / 虚线步道桥接 / 片区缝合 / 盘山急弯）、景区坐标唯一性 | **100 项通过，0 失败** |
| `ts_theme_tests` | 双主题语义颜色换算、幂等守卫、切换往返稳定性 | **all passed** |
| `test_llm_api` | 17 家大模型提供商的鉴权、请求体与响应解析；三家 SSE 增量解析、流式/非流式请求体一致性、回复缓存与失败不缓存、可重试状态判定 | **17 组 PASS** |
| `test_itinerary_agent` | 可执行行程 Agent：OPTW 定向越野求解器与双模约束解析 | **all passed** |
| `test_tile_cache` | 瓦片缓存 LRU 淘汰：上限内不删、超限删到 70%、不删光、最旧先删、最新保留（默认上限 3000 张） | **8 项通过** |

此外 `stream_probe`（不进 ctest，需先起 `tools/fake_llm_server.py`）验证流式链路：
增量分批到达、累积文本与最终结果一致、**生成期间主线程未被阻塞**（50 ms 心跳无一次超过 300 ms）。

服务端还有两个全栈脚本（自己起临时 SQLite、随机端口，不碰线上库）：

```bash
python tests/test_notifications.py     # 点赞/回复 → 私信通知链路，24 项
python tests/test_admin_backend.py     # 管理员 / 违禁词 / 私信 / 实时同步全栈回归，11 组
```

测试不依赖网络（`test_llm_api` 只测协议构造与解析）、不依赖 GUI、不依赖服务器，可在 CI 或干净机器上直接执行。

---

## 十、开发进度

| 阶段 | 时间 | 目标 | 状态 |
| :--- | :--- | :--- | :---: |
| 一、需求与契约冻结 | 2026.9 | 需求分析、架构设计、`include/` 接口冻结、数据采集 | ✅ 471 条真实景点 + 220 站点生成器 + 12 用户 |
| 二、核心数据结构与算法库 | 2026.10 | MinHeap、Trie、HashTable、有向图、Dijkstra/A\*、TSP、KMP/AC、Huffman/LZ77 | ✅ 8 个自研结构 + 20 余种算法，全部有单测与基准 |
| 三、业务联调与 Qt 界面 | 2026.11 | 多用户、推荐检索、地图导航、周边查询、日记社区 | ✅ 一体化主窗口六大页面全部接入真实后端 |
| 四、AIGC 集成与对比实验 | 2026.12 | AIGC 动画生成、多算法基准对比、大模型横向评测 | 🟡 分镜生成与 25 fps 渲染已实现（含离线降级），评测有初稿 |
| 五、服务器化改造 | 2026.12 | 账号/画像/收藏/足迹/日记改服务器存储，保留离线回退 | ✅ `server/` + `RemoteStore`，已部署并迁移 12 账号、30 篇日记 |
| 六、地图渲染重构 | 2026.12 | 平面图矢量瓦片化、卫星影像金字塔、真实路网提取 | ✅ TSVT 瓦片 + 13–18 级按需生成 + 路网骨架提取 |
| 七、视觉重设计与开屏动画 | 2026.12 | 深海→极光主题 token 化、开屏动画、设置页、自定义头像 | ✅ 控件位置不变的整体换肤 + 2.84 s 自绘开屏 + 本机偏好 |
| 八、文档定稿与打包验收 | 2027.1 前 | 8 项文档、`report.doc`、`run.exe` 打包 | ⬜ 未开始 |

---

## 十一、团队分工

| 成员 | 主要职责 | 核心模块 | 文档主笔 |
| :---: | :--- | :--- | :--- |
| **成员 A（组长）** | 架构统筹、接口契约、主干合并、地图渲染、打包 `run.exe` | 有向图、Dijkstra/A\*/ALT、分层图多交通方式、多点 TSP、矢量瓦片与路网提取 | 总体方案设计、路网导航详细设计、地图渲染、`report.doc` |
| **成员 B** | 数据工程、多用户管理、推荐与查询 | Top-K 最小堆、Trie、倒排索引 / 哈希表、Early-Exit Dijkstra 周边查询 | 需求分析与用例图、数据字典、推荐查询详细设计 |
| **成员 C** | 日记社区、全文检索与压缩、AIGC 与测试 | 动态哈希表、跳表、KMP/BMH/AC、Huffman/LZ77、AIGC 接入 | 日记/压缩/AIGC 详细设计、大模型评测、测试与用户手册 |

详细分工与接口边界见 [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md)。

---

## 十二、协作规范

### 12.1 分支策略

| 分支 | 用途 |
| :--- | :--- |
| `master` | 仅存放可编译、可演示的稳定版本，禁止 force push |
| `dev` | 日常开发集成分支，每周至少一次全员联调 |
| `feat/<成员>-<模块>` | 个人特性分支（如 `feat/a-routing`） |
| `fix/<问题>` | 缺陷修复分支 |

### 12.2 提交信息（Conventional Commits）

```text
feat(routing): 实现分层图步行+电瓶车混合最短时间策略
perf(recommend): 将 Top-10 推荐改为最小堆部分排序并补充基准测试
fix(diary): 修复 Huffman 解码空文件时的越界崩溃
docs(plan): 更新三人 AI 协作分工与接口契约
test(vector-tile): 补充 graphKey 缓存失效断言
```

### 12.3 编码约束（红线）

1. **禁止核心查询退化为 O(n)**：景点、设施、日记查询均须走索引，不得线性遍历。
2. **核心数据结构必须手写**：`src/ds/` 与 `src/core/` 内不得直接调用 `std::sort`、`std::priority_queue`、`std::unordered_map`、`std::map`、`std::set`、`std::string::find` 替代。
3. **每类核心功能保留 ≥ 2 种算法**：统一接口下的多实现，用于复杂度分析与实测耗时对比。
4. **契约先行**：跨模块交互先在 `include/` 定义结构体与接口签名，评审合并后再实现 `.cpp`。
5. **内存安全**：业务对象统一使用智能指针；自研数据结构显式实现 Rule of Five。
6. **每个手写结构/算法文件顶部注明**功能、时间复杂度、空间复杂度与边界条件。

---

## 十三、文档索引

| 文档 | 说明 | 状态 |
| :--- | :--- | :---: |
| [docs/README.md](docs/README.md) | 文档总导航索引与工程结构整理说明 | ✅ |
| [AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) | 三人协作规划：目标、架构、分工、里程碑、交付文档矩阵 | ✅ |
| [01 需求分析与用例图](docs/01_requirements.md) | 任务背景、用例图与描述、非功能需求、需求追溯矩阵 | ✅ |
| [02 总体方案设计](docs/02_architecture.md) | 设计目标与硬约束、分层架构、关键数据结构、接口契约 | ✅ |
| [03 数据结构说明与数据字典](docs/03_data_dictionary.md) | 数据分层、CSV 字段字典、自研结构规格、规模核对 | ✅ |
| [04 路网导航详细设计](docs/04_routing_detail.md) | Dijkstra/A\*/分层图/TSP 的伪码、复杂度与实测对比 | ✅ |
| [05 大模型能力评测](docs/05_llm_evaluation.md) | 不同大模型横向对比、所需开发能力、竞品优势 | 🟡 初稿 |
| [06 日记 / 检索 / 压缩 / AIGC](docs/06_member_c_design_and_test.md) | 成员 C 模块详细设计、实测基准与用户手册 | ✅ |
| [07 推荐 / 查询 / 周边](docs/07_recommend_query_detail.md) | 成员 B 模块的伪码、复杂度表、实测对比与边界条件 | ✅ |
| [09 环境搭建与问题记录](docs/09_env_and_issues.md) | 开发环境、配置步骤、常见编译与链接问题 | ✅ |
| [10 服务器存储与部署](docs/10_server_storage.md) | 表结构、接口清单、部署命令、验证结果、回滚方式 | ✅ |
| [11 矢量瓦片与地图渲染](docs/11_vector_tiles.md) | TSVT 格式、层级策略、渲染管线、路网提取与实测 | ✅ |
| [12 开屏动画「AI 智算路网」](docs/12_splash_animation.md) | 画面分层、2.84 s 时间轴、接入方式、启动策略、踩坑记录 | ✅ |
| [13 个人中心设置与本机偏好](docs/13_app_settings.md) | 设置页结构、开屏三档策略、界面缩放、快捷键、存储键与验证 | ✅ |
| [14 界面视觉重设计](docs/14_ui_redesign.md) | 深海 → 极光主题、设计 token、自绘底板、控件规范与各页落点 | ✅ |
| [15 双主题：浅色柔化与深色模式](docs/15_dark_mode.md) | 语义感知颜色换算、幂等守卫、事件拦截、富文本与地图盲区、10 个坑 | ✅ |
| [16 响应性优化](docs/16_performance.md) | 流式对话与 SSE 三家协议、回复缓存、指数退避重试、瓦片 LRU、启动提速 1654→985 ms | ✅ |
| [17 评论点赞 / 点踩 / 回复](docs/17_comment_reactions.md) | 富文本锚点伪按钮、一人一票与赞踩互斥、楼中楼一层、服务端迁移坑、四个 bug | ✅ |
| [18 管理员模式](docs/18_admin_console.md) | Web 管理后台 + Qt 控制台、封禁禁言、评论治理、违禁词与审计 | ✅ |
| [19 互动通知](docs/19_interaction_notifications.md) | 点赞/回复复用站内私信、去重窗口、楼中楼收件人语义、客户端角标与琥珀气泡 | ✅ |
| [data/README.md](data/README.md) | 数据来源与许可、字段字典、覆盖率与已知缺口 | ✅ |

---

## 十四、评价与改进方向

**已做对的地方**

- 核心算法与 Qt 彻底解耦，因此每个算法都能被命令行测试与基准直接驱动，实测数据可复现；
- 每类功能保留 ≥2 种算法并给出「为什么选它」的结论，而不是只堆实现；
- 把踩过的坑写进文档与 `AGENTS.md`（非对称代价矩阵不能套对称 2-opt 增量公式、占位图判据不能用于路网层、矢量/栅格坐标系不能混用），避免重复犯错。

**已知不足**

1. **合成站点仍需真实数据**：220 个内置站点中，只有被 `--focus` 精确命中的站点会去提取真实路网，其余仍用程序化生成图；应把热门站点的高德路网预生成并随仓库分发。
2. **真实路网提取依赖外部瓦片服务**：无网络时退化为合成图，且「某景点无路网」的情况目前提示不够醒目。
3. **多点 TSP 的 UI 上限**：分支限界在 k > 12 时切启发式，理论上可用「2-opt 初解 + 分支限界精修」进一步逼近最优。
4. **服务器为单机 SQLite**：适合课程演示与 12 人规模，并发写入高时需换 PostgreSQL 或加写队列。
5. **AIGC 依赖外部 API**：离线降级只能产出模板分镜，视频质量受限。

**下一步计划**

- 补齐热门站点的预生成真实路网；
- 把 `bench_routing` 的批量基准接入 CI，防止算法回归；
- 完善 `report.doc` 与用户手册，完成打包验收。

---

## 十五、与同类产品对比

| 对比维度 | 高德地图 / 马蜂窝 / 小红书 | 本系统（智游） |
| :--- | :--- | :--- |
| **场景闭环** | 查攻略、导航、写游记分散在不同 App | **旅游前 → 旅游中 → 旅游后** 一站式闭环 |
| **景区/校园内部导航** | 偏重城市公路，校园自行车道、景区固定电瓶车混合换乘与动态拥挤度建模不足 | 专为**内部有向图**建模，支持步行/自行车/电瓶车混合最短时间与多点途经最优路径 |
| **算法可控性** | 黑盒推荐，不可切换、无法对比 | **全透明自研算法**，可现场切换并实测对比多种检索、排序、压缩与选路算法 |
| **离线能力** | 高度依赖云端 | 纯 C++17 + Qt 6 本地运行，内置 **Huffman / LZ77 无损压缩归档**，零依赖打包 `run.exe` |
| **AIGC 体验** | 多为静态图文 | 结合日记图文与大模型一键生成分镜脚本与可播放的**个性化旅游动画** |

大模型能力横向对比（5 维度 / 满分 5 分）与「用大模型做系统开发需要具备什么能力」的总结见 [docs/05_llm_evaluation.md](docs/05_llm_evaluation.md)。

---

## 十六、参与贡献

1. Fork 本仓库并切换到 `dev` 分支；
2. 新建 `feat/<模块>-<简述>` 分支；
3. 遵守第十二节「编码约束（红线）」，补充对应单元测试与基准测试；
4. 提交 Pull Request 至 `dev`，至少一名组员 Review 通过后合入。

**安全提醒**：大模型 API Key、`config/secrets*.json`、`build/`、`*.exe`、AIGC 临时视频均已被 `.gitignore` 拦截，请勿强制添加。

---

## 十七、致谢

- 课程指导教师：张海旸（计算机学院）
- 数据来源：Wikidata（CC0 1.0）、中文维基百科（CC BY-SA 4.0）、Wikimedia Pageviews API（CC0）
- 地图底图与路网图层：高德开放平台瓦片服务（仅用于课程演示）
- 参考产品：高德地图、马蜂窝、携程（差异化定位：**景区/校园内部路网级**的个性化导航与社区）

本项目为北京邮电大学《数据结构》课程作业，版权归作者所有。
