# 基于大模型的个性化旅游系统 · travel_system

> 北京邮电大学 计算机学院《数据结构》课程大作业
> 课程周期：2026.9 —— 2027.1

![C++](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt](https://img.shields.io/badge/Qt-6-green)
![CMake](https://img.shields.io/badge/CMake-3.20%2B-lightgrey)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-orange)

---

## 一、项目简介

**travel_system** 是一个面向景区与校园场景的**个性化旅游系统**。系统覆盖「旅游前 — 旅游中 — 旅游后」的完整链路：

- **旅游前**：按热度、评价与个人兴趣推荐目的地，支持名称 / 类别 / 多关键字联合检索；
- **旅游中**：在景区或校园内部基于真实路网进行单点导航与多点途经路线规划，并支持最短距离、最短时间、多交通工具混合最短时间三种策略；选中地点后可查询周边服务设施；
- **旅游后**：撰写与浏览旅游日记，支持精确查找、全文检索、无损压缩存储，并可基于照片与文字描述通过 AIGC 生成旅游动画。

本项目的考核重点不是「把功能做出来」，而是**自行设计数据结构、自行实现核心算法，并对多种算法做性能与效果对比**。因此仓库中所有核心查询、排序、图算法、文本检索与压缩算法均为手写实现，**不使用 STL 现成容器/算法在核心路径上替代**（详见 [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) 中的「自研红线」）。

> 当前状态：**核心数据结构与算法库已全部落地并通过测试**（`ts_tests` 90 项、`test_member_b` 3255 项、`test_member_c` 全绿），**路网导航、推荐查询、日记社区三个界面均已接入真实后端并可运行**（`travel_system.exe --module=route|memberb|diary`）。账号、兴趣画像、收藏、足迹与日记已改为**服务器存储**（`http://47.93.87.66:8710`，SQLite + HTTP API），断网时自动回退本地文件，详见 [docs/10_server_storage.md](docs/10_server_storage.md)。各模块进度见第七节「开发进度」。

---

## 二、功能概览

| 模块 | 功能点 | 核心算法（自研） |
| :--- | :--- | :--- |
| **旅游推荐** | 按热度 / 评分 / 个人兴趣推荐目的地；不完整排序取 Top-10 且支持数据动态更新 | 手写**最小堆** Top-K、手写快排 / 归并三算法对比；**索引堆**支持 O(log N) 单点改分 |
| | 名称、类别、关键字多条件查询，结果可按评分 / 热度二次排序 | 手写 **Trie 树** + **倒排索引（2-gram 求交）** + **动态哈希表** |
| **路线规划** | 单点最优路径（最短距离 / 最短时间） | 手写二叉堆优化的 **Dijkstra**、`A*` |
| | 多交通工具混合最短时间（校园：步行 + 自行车；景区：步行 + 电瓶车） | **分层图 / 状态扩展最短路** |
| | 多点途经回路（起点 → 多目标 → 起点） | **回溯 / 分支限界**、**状压 DP（Held-Karp）**、**最近邻 + 2-opt** 三算法对比 |
| **场所查询** | 指定范围内设施按**真实路网距离**排序（禁止直线距离）、类别过滤、按类别名查找 | **带半径剪枝的 Early-Exit Dijkstra**（一次单源替代逐点查询）+ 手写堆排序 |
| **旅游日记** | 发布图文 / 视频日记，浏览量计热度，支持评分与推荐 | 手写**动态扩容哈希表**、手写红黑树 / 跳表对比 |
| | 按目的地查询、按标题精确查找、按正文全文检索 | **KMP / BM / AC 自动机** + 分词倒排索引 |
| | 日记文本压缩存储 | **Huffman** 与 **LZ77 / LZW** 压缩率与编解码耗时对比 |
| **AIGC 动画** | 由景点照片 + 文字描述生成分镜文案、风格化图像与短视频 | 大模型 API + FFmpeg 合成 |

---

## 三、数据规模要求

课程对数据量有硬性下限，本仓库的**实际落地值**如下（均可由测试与校验脚本复现）：

| 数据维度 | 课程要求 | 本仓库实际 | 落地位置与校验方式 |
| :--- | :--- | :--- | :--- |
| 景区 / 校园总数 | ≥ 200 个 | **471 个真实景点**（459 条维基采集 + 12 条人工补充）+ **220 个程序化站点**（100 景区 + 120 校园） | `data/raw/attractions.csv`、`Dataset::siteCount()`；`validate_data.py` |
| 单个景区 / 校园建筑物 | ≥ 20 个 | **20 个**（景点 / 教学楼 / 宿舍 / 办公 / 图书馆） | `src/storage/dataset.cpp`；`ts_tests` 断言 |
| 服务设施 | ≥ 10 种、≥ 50 个 | **10 类、52 个**（商店、食堂、洗手间、医务室、快递站、停车场等） | 同上 |
| 内部道路有向图边数 | ≥ 200 条 | **348 条有向弧/站点**（174 条双向道路展开，121 个节点） | 同上 |
| 系统用户数 | ≥ 10 人 | **12 个演示账号**（含兴趣画像、收藏、浏览历史） | `data/users/users.csv`；`test_member_b` 断言 |

**数据来源合规性**：真实景点数据来自 Wikidata（CC0 1.0）与中文维基百科（CC BY-SA 4.0）、浏览量来自 Wikimedia Pageviews API（CC0），**全部无需鉴权、无爬取商业站点**，可被第三方独立复现。字段含义、覆盖率与已知缺口见 [data/README.md](data/README.md)。

**道路模型**：拥挤度 `c ∈ (0, 1]`，真实速度 `v = c × v₀`；拥挤度随时间变化（8:00 与 18:00 双峰），用于模拟高峰 / 平峰时段的通行差异。

---

## 四、技术栈

| 层次 | 技术选型 | 实际使用情况 |
| :--- | :--- | :--- |
| 语言与标准 | C++17 | 全仓库统一，UTF-8 无 BOM，4 空格缩进 |
| 构建系统 | CMake ≥ 3.20 + Ninja | 3 个静态库 + 8 个可执行目标（7 个命令行 + 1 个 Qt GUI），`enable_testing()` 接入 CTest |
| 图形界面 | Qt 6（Widgets + QGraphicsView 矢量绘制） | 三个窗口共用 `travel_system.exe`：路网导航、景点推荐与查询（4 个 Tab）、日记社区，`--module=route` / `memberb` / `diary` 切换 |
| 网络请求 | Qt Network（`QNetworkAccessManager`） | 自建存储接口（HTTP/JSON）与 AIGC 调用共用，**不依赖 libcurl**；同步等待仅发生在用户点击后，带 8 秒超时 |
| JSON 解析 | Qt JSON（`QJsonDocument`） | 请求体与响应解析，**不引入第三方 JSON 库** |
| 多媒体合成 | FFmpeg（命令行调用，可选） | 存在 `ffmpeg` 时自动合成 MP4，缺失则导出 PNG 帧序列 |
| 持久化 | 服务器 SQLite 3 + HTTP/JSON（`server/`），本地 CSV / `.tdat` 作离线回退 | 账号、画像、收藏、足迹、日记落服务器；景点与路网仍随客户端分发 |
| 数据采集 | Python 3 标准库 | `urllib` + 手写正则解析，**不依赖 requests / bs4 / pandas** |
| 版本管理 | Git + Gitee | `master` 主干，Conventional Commits |

**架构分层**：

```text
+----------------------------------------------------------------------------------+
|                     表现层 (Qt 6 Widgets / QGraphicsView)                        |
|   路网导航(A)  ·  推荐查询(B：Top-K/多关键字/周边/多用户 4 Tab)  ·  日记社区(C)  |
+----------------------------------------------------------------------------------+
|                         业务服务层 (C++ Service)                                 |
|   RouteService(A) | NearbyService(B) | UserService(B) | DiaryService(C)          |
+----------------------------------------------------------------------------------+
|                         核心算法层 (Core Algorithms)                             |
|   ShortestPathSolver: Dijkstra / A* / 半径剪枝 Dijkstra           (A)            |
|   MultiModalSolver: 分层图最短路  TspPlanner: 分支限界/状压DP/2-opt (A)          |
|   RecommendEngine: Top-K 三算法  PoiQueryEngine: Trie+倒排+哈希     (B)          |
|   TextSearch: KMP/BM/AC + 倒排   Compression: Huffman/LZ77         (C)           |
+----------------------------------------------------------------------------------+
|                     自研数据结构层 (全部手写，不依赖 STL 容器)                   |
|   ArrayList | MinIndexHeap | BinaryHeap | DirectedGraph(链式邻接表)              |
|   HashTable(FNV-1a 链地址) | SkipList | Trie(字节级) | IndexedTopK / PostingList |
+----------------------------------------------------------------------------------+
|                       数据与持久化层 (Storage & External)                        |
|  471 条真实景点 CSV | 220 站点生成器 | 服务器 SQLite（账号/画像/收藏/足迹）      |
|  本地 CSV / .tdat（离线回退）| 大模型 HTTP API（分镜生成与动画渲染）             |
+----------------------------------------------------------------------------------+
```

---

## 五、仓库目录结构

```text
travel_system/
├── CMakeLists.txt                    # 顶层构建脚本（3 个静态库 + 8 个可执行目标）
├── run.bat                           # 一键运行（Windows）：缺 exe 时自动构建，自包含部署
├── run.sh                            # 一键运行（Git Bash / Linux / macOS）
├── server/                           # 服务器存储端（Python 3 标准库 + SQLite，无第三方依赖）
│   ├── server.py                     # HTTP/JSON 接口 + Token 鉴权 + 库表读写
│   ├── schema.sql                    # 建表脚本（WAL、外键、级联删除）
│   ├── travel-system.service         # systemd 单元（开机自启、崩溃重启）
│   └── deploy.sh                     # 一键部署（上传 + 安装 + 重启 + 健康自检）
├── config/server.json                # 服务器地址配置（--server > 环境变量 > 本文件 > 默认值）
├── AGENTS.md                         # 仓库级编码规范与自研红线（供 AI 与人工共用）
├── README.md / README.en.md          # 中英文说明
├── docs/                             # 过程文档与课程交付文档
│   ├── AI_COLLABORATION_PLAN.md      # 三人协作开发规划：分工、里程碑、文档矩阵
│   ├── 01_requirements.md            # 需求分析与用例图（成员 B）
│   ├── 02_architecture.md            # 总体方案设计与接口契约（成员 A）
│   ├── 03_data_dictionary.md         # 数据结构说明与数据字典（成员 B）
│   ├── 04_routing_detail.md          # 路网导航详细设计与算法对比（成员 A）
│   ├── 05_llm_evaluation.md          # 大模型能力对比与开发能力总结
│   ├── 06_member_c_design_and_test.md# 日记 / 检索 / 压缩 / AIGC 设计与实测（成员 C）
│   ├── 07_recommend_query_detail.md  # 推荐 / 查询 / 周边详细设计与算法对比（成员 B）
│   ├── 09_env_and_issues.md          # 环境搭建与问题记录
│   ├── 10_server_storage.md          # 服务器存储：方案、表结构、部署、验证与回滚
│   ├── 11_vector_tiles.md            # 矢量瓦片地图：渲染、缩放与路线拟合
│   ├── 12_splash_animation.md        # 开屏动画「AI 智算路网」设计与接入
│   ├── 13_app_settings.md            # 设置页：开屏策略、界面缩放与快捷键
│   └── 14_ui_redesign.md             # 界面视觉重设计：深海 → 极光主题与 token 体系
├── data/
│   ├── README.md                     # 字段字典、数据来源与许可、复现与自检命令
│   ├── raw/                          # 景点数据三阶段产物：SPARQL → 逐条富化 → 清洗后 CSV
│   └── users/users.csv               # 12 个演示账号（口令仅存摘要，不落明文）
├── scripts/crawler/                  # 数据采集与自检（Python 3，无第三方依赖）
│   ├── fetch_attractions.py          # 三阶段爬虫，支持断点续跑与离线重建
│   └── validate_data.py              # 编码 / 条数 / 去重 / 坐标 / 字段完整性自检
├── tools/
│   ├── seed_users.cpp                # 生成初始多用户数据集
│   └── remote_check.cpp              # 服务器存储端到端自检（注册 / 画像 / 日记往返）
├── include/                          # 公共头文件（契约层，改动需三人同步）
│   ├── common/                       # types.h / poi_types.h / diary_types.h
│   ├── ds/                           # ArrayList、MinIndexHeap、BinaryHeap、DirectedGraph、
│   │                                 # HashTable、SkipList、Trie、TopK（全部手写）
│   ├── core/                         # shortest_path / multimodal / tsp / text_search /
│   │                                 # compression / recommend / poi_query
│   ├── services/                     # route_service / diary_service / nearby_service /
│   │                                 # user_service
│   ├── storage/                      # dataset / csv_reader / attraction_catalog / user_store
│   ├── aigc/                         # 大模型分镜生成与动画渲染
│   └── ui/                           # Qt 界面头文件（diary_main_window.h）
├── src/                              # 与 include/ 对应的实现（core / services / storage /
│                                     # aigc / ui）
│   └── ui/                           # main.cpp（模块选择器）/ main_window（A）/
│                                     # member_b_main_window（B）/ diary_main_window（C）/
│                                     # remote_store（服务器存储的 HTTP 客户端）
└── tests/                            # 单元测试与基准
    ├── test_core.cpp                 # 成员 A：图与路网算法（90 项断言）
    ├── test_member_b.cpp             # 成员 B：推荐 / 查询 / 周边 / 多用户（3255 项断言 + 基准）
    ├── test_member_c.cpp             # 成员 C：检索 / 压缩 / 日记（含实测基准）
    └── bench_routing.cpp             # 成员 A：批量路网基准，输出 CSV
```

---

## 六、构建与运行

> 以下命令在 **Windows 11 + Qt 6.11.1 (mingw_64) + MinGW-w64 GCC 13.1.0 + CMake 3.30 + Ninja** 下逐条验证通过，
> Linux + GCC 11+ 同样适用（Qt 路径换成对应版本即可）。

### 6.1 环境依赖

| 依赖 | 版本要求 | 说明 |
| :--- | :--- | :--- |
| 编译器 | GCC 11+ / MSVC 2022 / Clang 14+ | 需支持 C++17 |
| CMake | ≥ 3.20 | 推荐 ≥ 3.30 |
| Qt | 6.2+（Widgets / Gui / Core / Network） | **可选**：未安装时自动跳过 GUI 目标，核心库与测试照常构建 |
| Ninja | 任意 | 也可用 MinGW Makefiles |
| Python | 3.9+（仅数据脚本） | 只用标准库，无需 pip 安装 |

> **重要**：Windows 下编译 Qt 程序必须使用 **与 Qt 同一套 MinGW 工具链**（如 `Qt/Tools/mingw1310_64`）。
> 用其他版本的 g++ 链接 Qt6 会报 `undefined reference to '__imp___argc'`（`libQt6EntryPoint.a` 不兼容）。

### 6.2 编译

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

### 6.3 运行与测试

#### 一键运行（推荐）

仓库最外层根目录自带多种一键打开方式，**无需深入 `build/bin/`，也不需要手动配置 PATH 或系统环境变量**：

| 场景 | 文件 / 命令 | 效果 |
| :--- | :--- | :--- |
| Windows 最外层快捷方式（最推荐） | 双击根目录 `智游·个性化旅游系统.lnk` | 带定制应用图标，零黑窗直启一体化桌面端（构建时自动生成） |
| Windows 无黑窗一键启动器 | 双击根目录 `启动智游系统.vbs` | 跨机器免配置静默启动 GUI；未编译时自动完成构建后启动 |
| Windows 脚本 / 命令行 | `run.bat` / `run.bat memberb` / `run.bat --module=memberb` | 单独运行一体化界面或透传参数直达指定模块（裸模块名与 `--module=` 等价） |
| Git Bash / Linux / macOS | `./run.sh` / `./run.sh memberb` | 同上 |

脚本做三件事：

1. `build/bin/travel_system.exe` 不存在时，自动定位本机 CMake / Ninja / MinGW / Qt 并完成一次 Release 构建；
2. 以仓库根目录为工作目录启动，保证程序按相对路径读到 `data/` 下的数据；
3. 只在本进程内调整环境变量，**不改动系统设置、不需要管理员权限**；程序异常退出时会暂停窗口便于看返回码。

> **为什么可以直接运行**：`CMakeLists.txt` 在 GUI 目标构建后会自动调用 `windeployqt`，把 Qt6 运行库、平台插件（`platforms/qwindows.dll`）、图像与 TLS 插件，以及 MinGW 运行时（`libgcc_s_seh-1.dll`、`libstdc++-6.dll`、`libwinpthread-1.dll`）一起拷进 `build/bin/`。因此 `build/bin/` 是**自包含**的：整个目录拷到另一台没装 Qt 的机器上也能直接双击运行，可直接作为课程要求的 `run.exe` 交付物。
> 若用 `-DTS_BUILD_GUI=OFF` 构建，则只有核心库与测试，不产生 GUI 与部署步骤。

#### 手动运行

```bash
./build/bin/ts_tests.exe          # 成员 A：图与路网算法，90 项断言
./build/bin/test_member_b.exe     # 成员 B：推荐/查询/周边/多用户，3255 项断言 + 4 组基准
./build/bin/test_member_c.exe     # 成员 C：检索/压缩/日记，含实测基准表
./build/bin/ts_bench.exe          # 成员 A：批量路网基准，输出 CSV

./build/bin/travel_system.exe                    # 一体化主窗口：首页 / 推荐 / 导航 / 日记 / AI / 个人中心
./build/bin/travel_system.exe --module=route     # 成员 A：路网导航与地图
./build/bin/travel_system.exe --module=memberb   # 成员 B：推荐 / 查询 / 周边 / 多用户（4 个 Tab）
./build/bin/travel_system.exe --module=diary     # 成员 C：日记社区 / 压缩 / AIGC
./build/bin/travel_system.exe --module=route --demo --shot ui.png
                                                 # 成员 A 自动规划示例路径并截图自检
./build/bin/travel_system.exe --module=memberb --demo --shot-dir shots/
                                                 # 成员 B 依次驱动 4 个 Tab 并逐页截图
./build/bin/remote_check.exe --server=http://47.93.87.66:8710
                                                 # 服务器存储端到端自检（注册→画像→日记→回读）
./build/bin/travel_system.exe                       # 按设置启动：默认仅首次启动播 2.84s 开屏，再进独立登录页
./build/bin/travel_system.exe --no-splash           # 本次跳过开屏，直接进登录页
./build/bin/travel_system.exe --splash              # 本次强制播放（不消耗「首次启动」的机会）
./build/bin/travel_system.exe --reset-splash        # 清掉「已播放过」，下次启动重新按首次处理
./build/bin/travel_system.exe --splash --shot sp.png  # 只截开屏的一帧（默认 1.6s）后退出
TS_SPLASH_CAPTURE_MS=1950 ./build/bin/travel_system.exe --splash --shot sp.png
                                                 # 指定截帧时刻，逐帧核对动画
./build/bin/travel_system.exe --auth=register --shot reg.png   # 直接停在注册标签（验收截图用）
./build/bin/travel_system.exe --login=xiaoyu:demo1234         # 走登录页表单登录（失败会显示行内红字）
./build/bin/travel_system.exe --page=5            # 直达个人中心（头像 / 账号资料 / 画像 / 收藏足迹 / 用户管理）
./build/bin/travel_system.exe --page=6            # 直达个人中心里的「设置」（开屏 / 界面缩放 / 快捷键 / 记住账号 / 数据位置）
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --page=5 --shot pc.png
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --page=6 --shot set.png
./build/bin/travel_system.exe --login=xiaoyu:demo1234 --remember   # 勾选「记住账号」→ 下次启动自动登录
./build/bin/travel_system.exe                       # 已记住账号时直接进主界面；否则停在登录页
./build/bin/travel_system.exe --forget-login        # 清除本机免登录令牌，回到登录页
./build/bin/travel_system.exe --page=1 --region=浙江省        # 景点推荐/检索只保留浙江（省 → 市 两级分类）
./build/bin/travel_system.exe --page=1 --region=浙江省/杭州市  # 精确到市；带「省/市」后缀也认（上海市 = 上海）
./build/bin/travel_system.exe --module=route --region=杭州市  # 实景地图的「当前园区」先按城市收窄
./build/bin/travel_system.exe --module=memberb --interest=上海 # 兴趣框里输地名 → 自动按地区筛选（不再当地名当兴趣词）
                                                 # 演示登录后截图（仍走完整口令校验）
```

#### 个人中心 · 自定义头像

点击头像本身或头像下方的「更换」任意选一张图（PNG/JPG/BMP/WebP 均可），系统会**居中裁成正方形、
缩放到 256×256** 后存为 `data/users/avatars/u<uid>.png`，界面按圆形显示并按 uid 回退到「首字母头像」。
「恢复默认」直接删掉这张 PNG；删除账号时同目录的头像一并清理。

头像按 uid 存本机文件、**不写进 `users.csv`**：服务器模式下启动会用服务端画像整体重建内存用户表，
账号表里的额外列会被覆盖；而头像属于本机资产，也不适合跟着账号同步。
详见 [docs/03_data_dictionary.md](docs/03_data_dictionary.md) 的 2.2 节。

```bash
./build/bin/travel_system.exe --page=5 --login=xiaoyu:demo1234   # 进个人中心看头像（演示账号已设一张示例图）
```

#### 个人中心 · 设置（本机偏好）

个人中心头部右上角「设置」（未登录时是登录卡片底部的「本机设置」文字链接）进入本机设置页，
**不依赖登录**，也**不跟着账号走**——它描述的是这台机器：换人登录、掉线、服务器不可用都不影响。

| 设置项 | 可选值 | 说明 |
| :--- | :--- | :--- |
| 开屏动画 | 仅首次启动播放（默认）/ 每次启动都播放 / 不播放 | 「预览一次」立即重播，不消耗首次机会；「重置为首次启动」清掉已播标记 |
| 界面缩放 | 90% / 100%（默认）/ 110% | 整窗等比缩放，字号、间距、图标一起变；改完需重启，旁边的「立即重启应用」一键完成 |
| 快捷键 | 只读 | `Ctrl+1…6` 切换页面，`Ctrl+P` 打开设置（`Ctrl+,` 亦可，但常被输入法占用），`Esc` 跳过开屏 |
| 记住登录状态 | 勾选 / 取消 | 与登录页「记住账号」共用同一个偏好与令牌；「清除本机登录令牌」只清令牌、不退出当前登录 |
| 账户数据位置 | 只读 | 显示 `users.csv` 与 `avatars/` 的绝对路径，可一键打开目录排障 |

设置页右上角的徽标显示**本次实际走的数据源**（绿「服务器数据」/ 蓝「本机数据」）：
配了服务器却断网时程序会退回本地 CSV，这时徽标是蓝的，卡片里也会点破这一点。

开屏默认**只在首次启动播一次**：第一次启动完整播完 2.84 s 并记录时间，之后启动直接进登录页；
答辩 / 演示机想每次都播，把下拉框切到「每次启动都播放」即可（立即生效，下次启动开始）。

偏好存在 `QSettings`（`TravelAI` / `ZhiYou`，键 `app/splash/*`、`app/ui/scale`），与免登录令牌同一处但互不影响；
「恢复默认设置」只重置这三项，不动账号与令牌。细节与踩坑见 [docs/13_app_settings.md](docs/13_app_settings.md)。

#### 开屏动画 · AI 智算路网

启动时先播 2.84 s 的开屏：深色路网底上，扫描波自西向东点亮 15 个城市节点，
AI 先铺出两条虚线备选路线，再收束成一条发光主干线（昆明 → 成都 → 兰州 → 西安 → 郑州 → 武汉 → 杭州 → 北京），
光标沿线跑到终点后整体上移淡出，无缝露出登录页。节点按真实经纬度的相对位置摆放，地名标注让画面读起来像中国地图。

实现是**一个 QWidget 全自绘**（`src/ui/splash_screen.cpp`，不依赖任何图片资源）：一条时间轴驱动全部元素，
背景只渲染一次后逐帧贴图，描边与光标共用同一个「按长度截取折线」的函数。点击窗口或按 `Esc` 可跳过。

`--shot` / `--demo` / `--module=*` 三种模式默认**不播开屏**，避免验收截图拍到开屏；
需要单独截开屏时用 `--splash --shot`。**默认策略是「仅首次启动播放」**，在
「个人中心 → 设置 → 启动体验」里可改成每次播放 / 不播放，也可以用 `--reset-splash` 重新体验首次启动。
设计与踩坑见 [docs/12_splash_animation.md](docs/12_splash_animation.md)，
设置页与偏好存储见 [docs/13_app_settings.md](docs/13_app_settings.md)。

#### 服务器存储（账号 / 画像 / 收藏 / 足迹 / 日记）

账号与日记默认走服务器 `http://47.93.87.66:8710`。地址优先级：
`--server=<url>` > 环境变量 `TS_SERVER_URL` > `config/server.json` > 编译期默认值。
服务器不可用时自动回退 `data/users/users.csv` 与 `data/diaries.tdat`，界面不阻塞。

```bash
./build/bin/travel_system.exe --module=memberb                    # 连默认服务器
./build/bin/travel_system.exe --module=diary --server=http://127.0.0.1:8799   # 连本地调试服务端
TS_SERVER_URL=http://127.0.0.1:9 ./build/bin/travel_system.exe --module=diary # 强制纯本地模式

python server/server.py --host 127.0.0.1 --port 8799 --db /tmp/travel.db      # 本机起一个服务端
```

部署、表结构、迁移与回滚方式见 [docs/10_server_storage.md](docs/10_server_storage.md)。

数据准备（本仓库已提交成品数据，以下命令仅用于复现或扩容）：

```bash
python scripts/crawler/fetch_attractions.py build   # 离线由 JSON 重建 CSV（秒级、结果确定）
python scripts/crawler/validate_data.py             # 数据自检
./build/bin/seed_users.exe data/users/users.csv     # 重建 12 个演示账号（口令 demo1234）
```

> 演示口令统一为 `demo1234`，CSV 中只保存「FNV-1a 1024 轮迭代 + 每用户独立盐」的摘要，**不存明文**。

### 6.4 大模型 API 配置

AIGC 模块需要大模型 API Key。**严禁将密钥硬编码进源码或提交到仓库**，请通过环境变量注入：

```bash
export TRAVEL_LLM_API_KEY="your-api-key"
export TRAVEL_LLM_BASE_URL="https://api.example.com/v1"
```

也可使用被 `.gitignore` 忽略的 `config/secrets.local.json`。未配置 Key 时 AIGC 模块自动降级为**离线分镜模板**，界面与测试仍可完整运行。

---

## 七、开发进度

| 阶段 | 时间 | 目标 | 状态 |
| :--- | :--- | :--- | :---: |
| 一、需求与契约冻结 | 2026.9 | 需求分析、架构设计、`include/` 接口冻结、数据采集 | ✅ 完成：471 条真实景点 + 220 站点生成器 + 12 用户 |
| 二、核心数据结构与算法库 | 2026.10 | MinHeap、Trie、HashTable、有向图、Dijkstra/`A*`、TSP、KMP/AC、Huffman/LZ77 | ✅ 完成：8 个自研结构 + 20 余种算法，全部有单测与基准 |
| 三、业务联调与 Qt 界面 | 2026.11 | 多用户、推荐检索、地图导航、周边查询、日记社区 | ✅ 完成：路网导航、推荐查询（Top-K / 多关键字 / 周边 / 多用户 4 个 Tab）、日记社区三个界面均已接入真实后端并可运行 |
| 四、AIGC 集成与对比实验 | 2026.12 | AIGC 动画生成、多算法基准对比、大模型横向评测 | 🟡 进行中：分镜生成与 25fps 渲染已实现（支持离线降级），评测文档有初稿 |
| 五、服务器化改造 | 2026.12 | 账号 / 画像 / 收藏 / 足迹 / 日记改服务器存储，保留离线回退 | ✅ 完成：`server/`（Python + SQLite）+ `RemoteStore`，已部署 47.93.87.66:8710，12 账号与 30 篇日记迁移完毕 |
| 六、文档定稿与打包验收 | 2027.1 前 | 9 项文档、`report.doc`、`run.exe` 打包 | ⬜ 未开始 |

各模块的实测数据见 [docs/04_routing_detail.md](docs/04_routing_detail.md)、[docs/07_recommend_query_detail.md](docs/07_recommend_query_detail.md)、[docs/06_member_c_design_and_test.md](docs/06_member_c_design_and_test.md)。

---

## 八、团队分工

| 成员 | 主要职责 | 核心模块 | 文档主笔 |
| :---: | :--- | :--- | :--- |
| **成员 A（组长）** | 架构统筹、接口契约、主干合并、打包 `run.exe` | 有向图、Dijkstra/`A*`、分层图多交通方式、多点 TSP（分支限界 / 状压 DP / 2-opt）、`QGraphicsView` 地图 | 总体方案设计、路网导航详细设计、`report.doc` |
| **成员 B** | 数据工程、多用户管理、推荐与查询 | Top-K 最小堆、Trie、倒排索引 / 哈希表、Early-Exit Dijkstra 周边查询 | 需求分析与用例图、数据字典、推荐查询详细设计 |
| **成员 C** | 日记社区、全文检索与压缩、AIGC 与测试 | 动态哈希表、红黑树 / 跳表、KMP/BM/AC、Huffman/LZ77、AIGC 接入 | 日记 / 压缩 / AIGC 详细设计、大模型评测报告、测试与用户手册 |

详细分工与接口边界见 [docs/AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md)。

---

## 九、协作规范

### 9.1 分支策略

| 分支 | 用途 |
| :--- | :--- |
| `master` | 仅存放可编译、可演示的稳定版本，禁止 force push |
| `dev` | 日常开发集成分支，每周至少一次全员联调 |
| `feat/a-routing`、`feat/b-recommend`、`feat/c-diary-aigc` | 个人特性分支 |
| `fix/<issue-desc>` | 缺陷修复分支 |

### 9.2 提交信息

采用 Conventional Commits 前缀：

```text
feat(routing): 实现分层图步行+电瓶车混合最短时间策略
perf(recommend): 将 Top-10 推荐改为最小堆部分排序并补充基准测试
fix(diary): 修复 Huffman 解码空文件时的越界崩溃
docs(plan): 更新三人 AI 协作分工与接口契约
test(facility): 新增 200 边路网下周边设施查询正确性测试
```

### 9.3 编码约束（红线）

1. **禁止核心查询退化为 O(n)**：景点、设施、日记查询均须走索引，不得线性遍历。
2. **核心数据结构必须手写**：排序、查找、图论、文本检索、无损压缩不得直接调用 `std::sort`、`std::priority_queue`、`std::unordered_map`、`std::string::find` 替代。
3. **每类核心功能保留 ≥ 2 种算法**：统一接口下的多实现，用于复杂度分析与实测耗时对比。
4. **契约先行**：跨模块交互先在 `include/` 定义结构体与接口签名，评审合并后再实现 `.cpp`。
5. **内存安全**：业务对象统一使用智能指针；自研数据结构明确 RAII 析构与 Rule of Five。

---

## 十、文档

| 文档 | 说明 | 状态 |
| :--- | :--- | :---: |
| [AI_COLLABORATION_PLAN.md](docs/AI_COLLABORATION_PLAN.md) | 三人协作开发规划：目标、架构、分工、里程碑、8 项交付文档矩阵 | ✅ |
| [01 需求分析与用例图](docs/01_requirements.md) | 任务背景、用例图与用例描述、非功能需求、需求追溯矩阵 | ✅ |
| [02 总体方案设计](docs/02_architecture.md) | 设计目标与硬约束、分层架构、关键数据结构、自研算法清单、接口契约 | ✅ |
| [03 数据结构说明与数据字典](docs/03_data_dictionary.md) | 数据分层、CSV 字段字典、自研结构规格、内存实体关系、规模核对 | ✅ |
| [04 路网导航详细设计与算法对比](docs/04_routing_detail.md) | Dijkstra/`A*`/分层图/TSP 的伪码、复杂度与实测对比 | ✅ |
| [05 大模型能力评测](docs/05_llm_evaluation.md) | 不同大模型横向对比与开发能力总结 | 🟡 初稿 |
| [06 日记 / 检索 / 压缩 / AIGC 设计与实测](docs/06_member_c_design_and_test.md) | 成员 C 模块详细设计、实测基准与用户使用说明 | ✅ |
| [07 推荐 / 查询 / 周边详细设计与算法对比](docs/07_recommend_query_detail.md) | 成员 B 模块的伪码、复杂度表、实测对比与边界条件 | ✅ |
| [09 环境搭建与问题记录](docs/09_env_and_issues.md) | 开发环境、配置步骤、常见编译与链接问题 | ✅ |
| [10 服务器存储与部署](docs/10_server_storage.md) | 现状梳理、表结构、接口清单、部署命令、验证结果、回滚方式 | ✅ |
| [11 矢量瓦片与地图渲染](docs/11_vector_tiles.md) | 瓦片格式、解析与渲染管线、精度与性能取舍 | ✅ |
| [12 开屏动画「AI 智算路网」](docs/12_splash_animation.md) | 画面分层、2.84 s 时间轴、接入方式、启动策略、踩坑记录 | ✅ |
| [13 个人中心设置与本机偏好](docs/13_app_settings.md) | 设置页结构、开屏三档策略、界面缩放、快捷键、记住账号语义、存储键、验证与 11 个坑 | ✅ |
| [data/README.md](data/README.md) | 数据来源与许可、字段字典、覆盖率与已知缺口、复现命令 | ✅ |

课程要求最终交付目录命名为 `姓名1-姓名2-姓名3`，包含 `report.doc`、`run.exe`、`source_code/`、`document/` 四部分。

---

## 十一、参与贡献

1. Fork 本仓库并切换到 `dev` 分支；
2. 新建 `feat/<模块>-<简述>` 分支；
3. 遵循第 9.3 节「编码约束（红线）」，补充对应单元测试与基准测试；
4. 提交 Pull Request 至 `dev`，至少一名组员 Review 通过后合入。

**安全提醒**：大模型 API Key、`config/secrets*.json`、`build/`、`*.exe`、AIGC 临时视频均已被 `.gitignore` 拦截，请勿强制添加。

---

## 十二、致谢

- 课程指导教师：张海旸（计算机学院）
- 参考产品：高德地图、马蜂窝、携程（差异化定位：**景区/校园内部路网级**的个性化导航与社区）

本项目为北京邮电大学《数据结构》课程作业，版权归作者所有。
