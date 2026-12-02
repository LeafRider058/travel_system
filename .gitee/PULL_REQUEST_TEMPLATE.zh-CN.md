### 相关的Issue

基于高德真实地图瓦片智能生成贴合路网（自动避水沿路）并放大高清视野，实现沿真实道路规划导航。

### 原因（目的、解决的问题等）

彻底解决程序化假网格与真实地图不符、以及真实地点在画面中过小的问题，让全部 Dijkstra / A* / 混合交通分层图 / TSP 多点回路算法均运行在**从真实地图提取且逐像素贴合真实道路**的有向图上。

### 描述（做了什么，变更了什么）

1. **新增高德地图智能路网提取器 (`src/ui/map_road_extractor.h/.cpp`)**：
   - 解析拼接后的真实高德 2D 瓦片像素，精准识别真实水域（`RGB(160,204,252)` 湖蓝）与真实主/次干道走廊（黄/橙主干道与纯白次干道）；
   - 将候选节点智能吸附到真实道路中心、严格禁止跨水连边、按 Web Mercator 真实米制换算边长，并通过 BFS 保留最大连通分量与道路枢纽地标 POI。
2. **新增真实路网动态注入接口 (`include/ds/directed_graph.h`, `include/services/route_service.h/.cpp`)**：
   - 新增 `RouteService::applyCustomGraph(...)` 与 `DirectedGraph::mutableNode(...)`，无缝接入所有现有自研最短路与 TSP 求解器。
3. **高清大视野与 1:1 像素对齐 (`src/ui/map_view.h/.cpp`, `src/ui/main_window.h/.cpp`, `CMakeLists.txt`)**：
   - 升级为 `z = 16`（景区）/ `z = 17`（高校）的 `4×3`（`1024×768`）高清瓦片视口，真实建筑与地标放大清晰可读；
   - 无论当前处于「高德平面图」还是「高德卫星图」，均自动拼接 2D 瓦片完成路网提取并触发主窗口无闪烁重绘路网与实时路径规划。
4. 更新 `.gitee/ISSUE_TEMPLATE.zh-CN.md` 与 `.gitee/PULL_REQUEST_TEMPLATE.zh-CN.md`。

### 测试用例（新增、改动、可能影响的功能）

1. 使用 Qt 6.8.3 + MinGW 13.1.0 + CMake + Ninja 全量编译通过并自动部署 Qt 运行时。
2. 运行 `ctest --test-dir build --output-on-failure`，成员 A/B/C 全部 3 组单元测试 100% PASS。
3. 实机截取西湖「高德平面图」与「高德卫星图」运行画面，确认路网自动避开北里湖/岳湖水域，导航路径逐像素贴合真实主干道曲线且画面清晰放大。
