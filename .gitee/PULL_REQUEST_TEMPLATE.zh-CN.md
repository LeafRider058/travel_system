### 相关的Issue

成员 C（RobyYoung）全模块实现：自研数据结构与算法库 + 旅游日记服务 + AIGC 旅游动画 + Qt 6 桌面前端 + 单元测试/基准测试 + 课程评测文档。

### 原因（目的、解决的问题等）

按照课程 PPT 与 `docs/AI_COLLABORATION_PLAN.md` 的分工要求，使用 C++17 + Qt 6 完成成员 C 负责的旅游后核心子系统，严格遵守“核心算法全部自研、杜绝 O(n) 查询、多算法量化对比”的考核红线，并为成员 A/B 提供无 Qt 依赖的静态库与清晰头文件契约。

### 描述（做了什么，变更了什么）

1. **公共数据模型与自研数据结构**：新增 `include/common/diary_types.h`、`include/ds/hash_table.h`（FNV-1a 动态扩容哈希表）、`include/ds/skip_list.h`（概率跳表）、`include/ds/min_heap.h`（二叉最小堆、$O(N \log K)$ Top-K 局部排序与三数取中快排）。
2. **核心算法库**：新增 `src/core/text_search.cpp`（KMP、Boyer-Moore-Horspool、AC 自动机、UTF-8 倒排索引）与 `src/core/compression.cpp`（Huffman 编码与 LZ77 滑动窗口无损压缩）。
3. **业务服务与 AIGC 动画**：新增 `src/services/diary_service.cpp`（多用户日记管理、热度/评分、多索引检索、`.tdat` 压缩持久化与基准压测套件）及 `src/aigc/aigc_animator.cpp`（支持大模型 API 调用与离线智能分镜降级、Qt 25fps Ken Burns 动画渲染与导出）。
4. **Qt 6 前端与构建配置**：新增 `CMakeLists.txt`、`src/ui/diary_main_window.cpp`、`src/ui/main.cpp`，提供 4 个功能页（日记推荐检索 / 撰写压缩 / AIGC 动画工作室 / 性能实验台）。
5. **测试与文档**：新增 `tests/test_member_c.cpp`、`docs/05_llm_evaluation.md`、`docs/06_member_c_design_and_test.md`，并更新 `.gitee/` 记录文件。

### 测试用例（新增、改动、可能影响的功能）

1. 使用 Qt 6.8.3 + MinGW 13.1.0 + CMake 3.30.5 + Ninja 1.12.1 在 `Release` 模式下一次性零报错编译通过 `travel_diary_core`、`travel_diary_app.exe`、`test_member_c.exe`。
2. 运行 `test_member_c.exe`，5 组单元测试 100% PASS（HashTable/SkipList、MinHeap Top-K/QuickSort、KMP/BM/AC/倒排索引、Huffman/LZ77 边界与无损校验、DiaryService 端到端与 `.tdat` 压缩持久化）。
3. 实测多算法基准数据：HashTable(0.2624ms) vs SkipList(0.7218ms)、MinHeap Top-10(0.0391ms) vs QuickSort(2.9311ms)、倒排索引(0.2487ms) vs BM(0.7630ms) vs KMP(1.2463ms) vs AC(2.5756ms)、Huffman(72.3%) vs LZ77(6.2%)，均已写入文档。
