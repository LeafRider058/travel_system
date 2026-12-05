# 02 · 总体方案设计说明

> 主笔：成员 A｜互审：全员
> 对应课程文档第 3 项「总体方案设计说明」

## 1. 设计目标与约束

系统面向**景区 / 校园内部路网**做个性化旅游服务，与高德、马蜂窝等产品的差异在于：
通用地图产品只在城市道路级别做导航，景区/校园内部的步道、电瓶车专线、单行线、时段性拥堵
通常不可见；本系统把「内部路网」作为一等公民，并把课程要求的数据结构与算法作为实现手段。

硬约束（来自课程要求）：

| 维度 | 要求 | 本系统实现 |
| :--- | :--- | :--- |
| 景区/校园 | ≥ 200 | 220（100 景区 + 120 校园） |
| 单站点建筑 | ≥ 20 | 20（景点/教学楼/宿舍/办公/图书馆） |
| 服务设施 | ≥ 10 类、≥ 50 个 | 10 类、52 个 |
| 有向边 | ≥ 200 | 348 条/站点 |
| 用户 | ≥ 10 | 由成员 B 的 UserService 提供 |
| 核心算法 | 自研 + 多算法对比 | 全部手写，见第 5 节 |

## 2. 分层架构

```text
┌──────────────────────────────────────────────────────────────┐
│ 表现层  Qt 6 Widgets + QGraphicsView                         │
│ 站点选择 / 时间轴 / 度量选择 / 选点 / 路径高亮 / 对比面板      │
├──────────────────────────────────────────────────────────────┤
│ 业务服务层  RouteService（成员 A）                            │
│  UserService / RecommendService / FacilityService / DiaryService（B、C）│
├──────────────────────────────────────────────────────────────┤
│ 核心算法层                                                    │
│  ShortestPathSolver（Dijkstra / A*）                          │
│  MultiModalSolver（分层图）    TspPlanner（B&B / HK / 2-opt） │
├──────────────────────────────────────────────────────────────┤
│ 数据结构层（全部手写）                                        │
│  ArrayList / MinIndexHeap / DirectedGraph（邻接表链式数组）    │
├──────────────────────────────────────────────────────────────┤
│ 数据层  Dataset（程序化生成 + CSV 导入）                       │
└──────────────────────────────────────────────────────────────┘
```

依赖方向自上而下单向：UI 只依赖 `RouteService` 的公开接口，Service 只依赖 `core/` 与 `ds/`，
`ds/` 不认识任何业务概念。

表现层内部另有一个**身份中枢** `src/ui/user_session.{h,cpp}`（`UserSession : QObject`）：
它持有全局唯一的 `UserService` 与 `currentUid_`，把「我是谁 / 我能不能改这个账号 / 改完是否落盘」
收在一处，侧栏账号卡、多用户页、个人中心都向它取状态，不再各自维护 `currentUserId_`。
它同时是**本地 CSV 与服务器存储的切换点**：`setRemoteBacked(true)` 时账号表由服务端托管、
本地改密与账号治理自动禁用。详见 `docs/07_recommend_query_detail.md` 的 5.5–5.9 与 `docs/10_server_storage.md`。

登录 / 注册界面独立成 `src/ui/auth_page.{h,cpp}`，位于顶层 `QStackedWidget` 的 0 号页（主界面是 1 号页），
未登录启动时先看到它；它不直接调用 `UserService`，只调 `UserSession::login / registerAndLogin`，
因此本地摘要校验与服务器 PBKDF2 校验共用同一条路径（详见 `docs/07` 5.6）。

## 3. 关键数据结构设计

### 3.1 ArrayList&lt;T&gt;（`include/ds/array_list.h`）
- 连续内存 + 2 倍扩容；`reserve / pushBack / resize / operator[]`。
- 实现 Rule of Five，提供深拷贝与移动语义，避免自研容器成为内存泄漏源。

### 3.2 MinIndexHeap（`include/ds/binary_heap.h`）
- 二叉最小堆 + **索引数组** `pos_[id]`，支持 `insertOrDecrease` 与 `decreaseKey`。
- 与 `std::priority_queue` 的区别：支持 decrease-key，Dijkstra 中每个节点只入堆一次，
  堆规模从 O(E) 降到 O(V)，且能 O(1) 判断节点是否在堆中。
- 复杂度：插入/下降 O(log V)，取最小 O(1)。

### 3.3 DirectedGraph（`include/ds/directed_graph.h`）
采用**链式邻接表**（`head_[] + next_[] + arcTo_[] ...`）而非 `vector<vector<Arc>>`：

| 指标 | 链式数组 | vector-of-vector |
| :--- | :--- | :--- |
| 单节点遍历局部性 | 好（同一数组连续段） | 差（多次指针跳转） |
| 内存分配次数 | 6 次（按边数扩容） | V 次（每节点一个 vector） |
| 缓存友好度 | 高 | 低 |

道路模型：一条逻辑道路 `EdgeInfo{u, v, length, idealSpeed, mask, cOffPeak, cPeak, bidirectional}`，
双向道路生成两条弧并共享同一个 `edgeId`，因此**实时拥挤度只需更新一处**。

拥挤度随时间变化（`std::exp` 双峰模型）：

```
c(e, t) = c_off + (c_peak - c_off) · w(t)
w(t)     = max( exp(-0.5·((h-8)/1.1)²), exp(-0.5·((h-18)/1.4)²) )   h = 当前小时
v_eff(e, mode, t) = min(idealSpeed(e), modeCap(mode)) · c(e, t)
```

`c ∈ (0.02, 1]`，满足课程「拥挤度 (0,1]」要求；`modeCap` 取步行 1.35 / 自行车 4.2 / 电瓶车 6.9 m/s。

## 4. 站点数据生成（`src/storage/dataset.cpp`）

成员 B 负责真实数据采集；本模块提供**可复现**的兜底数据集，保证算法开发不被数据阻塞：

1. 7×7 路口网格（约 600×600 米），环状主干道允许 `步行|自行车|电瓶车`，内部道路仅 `步行|自行车`。
2. 20 个建筑、52 个设施按「吸附到最近路口 + 随机偏移」的方式挂接，形成真实的支路拓扑。
3. 固定 LCG 种子（`index * 2654435761 + 12345`），同一站点每次生成结果完全一致，
   保证单元测试与基准测试可比。

规模：**121 节点 / 348 条有向边 / 72 个 POI / 10 类设施**。

## 5. 自研算法清单（成员 A）

| 算法 | 文件 | 时间复杂度 | 空间 |
| :--- | :--- | :--- | :--- |
| 堆优化 Dijkstra | `src/core/shortest_path.cpp` | O((V+E) log V) | O(V+E) |
| A*（欧氏启发） | 同上 | 最坏同上，平均显著更少扩展 | O(V+E) |
| 半径剪枝 Dijkstra | 同上 | 早期退出，≤ O((V+E) log V) | O(V+E) |
| 分层图多交通方式最短路 | `src/core/multimodal.cpp` | O((2V+2E) log 2V) | O(2V) |
| 回溯 + 分支限界 TSP | `src/core/tsp.cpp` | 最坏 O(k!)，限界剪枝后实测可控 | O(k) |
| 状压 DP（Held-Karp） | 同上 | O(2^k · k²) | O(2^k · k) |
| 最近邻 + 2-opt | 同上 | O(k²) / 轮，迭代上限 200 轮 | O(k) |

## 6. 模块接口契约（节选）

```cpp
// include/services/route_service.h
bool selectSite(int index);
RouteResult planSingle(NodeId s, NodeId t, Metric m, uint8_t modeMask, double clock, bool useAstar);
RouteResult planMultimodal(NodeId s, NodeId t, double clock);
RoundTripPlan planRoundTrip(NodeId start, const ArrayList<NodeId>& targets,
                            TspAlgorithm algo, Metric m, double clock);
AlgoCompare compareSingle(NodeId s, NodeId t, Metric m, uint8_t modeMask, double clock);
```

`RouteResult` 同时返回 `cost`（目标函数值）、`distance`（路网长度）、`seconds`（通行时间）、
`settled/relaxed`（算法内部计数）与 `micros`（耗时），使 UI、单元测试、基准测试共享同一份数据。

## 7. 构建与运行

```bash
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH=<Qt>/6.8.0/mingw_64
cmake --build build -j
./build/bin/ts_tests.exe          # 90 项单元测试
./build/bin/ts_bench.exe bench    # 输出 5 份 CSV
./build/bin/travel_system.exe     # Qt 界面
```

未安装 Qt 时 CMake 会跳过 GUI 目标，核心库与测试仍可构建（`-DTS_BUILD_GUI=OFF` 可显式关闭）。
