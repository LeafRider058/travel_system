# 成员 C 模块详细设计、实测性能对比与用户使用说明

> **负责成员**：成员 C（RobyYoung）  
> **覆盖模块**：旅游日记统一管理与社区、多算法精确/全文检索、无损压缩持久化存储、AIGC 旅游动画生成、Qt 6 桌面前端与性能基准测试  
> **编译验证环境**：Windows 11 / Qt 6.8.3 (`win64_mingw`) / MinGW-w64 g++ 13.1.0 / CMake 3.30.5 / Ninja 1.12.1 (`Release` 模式)

---

## 1. 模块架构与文件清单

| 层级 | 文件路径 | 核心职责 |
| :--- | :--- | :--- |
| 数据模型 | `include/common/diary_types.h` | 定义 `DiaryEntry`、压缩/检索/排序枚举、基准测试与 AIGC 分镜结构体 |
| 自研数据结构 | `include/ds/hash_table.h` | 自研 FNV-1a 链地址法动态扩容哈希表（平均 $O(1)$，装载因子 $>0.75$ 自动倍增） |
| 自研数据结构 | `include/ds/skip_list.h` | 自研概率跳表（期望 $O(\log n)$，用于高频变更标题查询与哈希表对比） |
| 自研数据结构 | `include/ds/min_heap.h` | 自研二叉最小堆、`selectTopK()` $O(N \log K)$ 局部排序、三数取中 `quickSort()` |
| 核心算法 | `include/core/text_search.h` / `src/core/text_search.cpp` | 手写 KMP、Boyer-Moore-Horspool、Aho-Corasick 自动机、UTF-8 双字 Bi-gram 倒排索引 |
| 核心算法 | `include/core/compression.h` / `src/core/compression.cpp` | 手写 Huffman 最优前缀编码（基于自研最小堆）与 LZ77 滑动窗口无损压缩 |
| 业务与持久化 | `include/services/diary_service.h` / `src/services/diary_service.cpp` | 统一日记管理、热度/评分、多索引同步、`.tdat` 二进制压缩持久化与内置压测套件 |
| AIGC 动画 | `include/aigc/aigc_animator.h` / `src/aigc/aigc_animator.cpp` | OpenAI 兼容大模型 API 分镜生成（支持离线降级）+ Qt 25fps Ken Burns 渲染与 MP4/帧序列导出 |
| Qt 6 前端 | `include/ui/diary_main_window.h` / `src/ui/diary_main_window.cpp` | 4 标签页桌面应用（日记社区与检索 / 撰写与压缩 / AIGC 动画工作室 / 性能实验台） |
| 测试与压测 | `tests/test_member_c.cpp` | 5 组端到端单元测试 + 4 组多算法量化基准测试 |

---

## 2. 核心算法思想与复杂度分析

### 2.1 高频变更下的精确标题查找：`HashTable` vs `SkipList`
- **动态哈希表 (`HashTable`)**：采用 FNV-1a 64-bit 哈希 + 链地址法 + 0.75 负载因子自动扩容。平均查找/插入/删除复杂度 **$O(1)$**，空间 $O(n)$。
- **概率跳表 (`SkipList`)**：采用 $p = 0.25$ 几何随机层高（xorshift64\*），无需红黑树复杂旋转即可维持期望 **$O(\log n)$** 查找/插入/删除，且天然支持按标题字典序范围遍历。

### 2.2 日记 Top-K 推荐：`MinHeap` 局部排序 vs `QuickSort` 完全排序
- **最小堆局部排序 (`selectTopK`)**：仅维护大小为 $K$（如 Top-10）的最小堆，遍历 $N$ 篇日记时仅当新元素优于堆顶才执行 `replaceTop` 下滤，时间复杂度 **$O(N \log K)$**，额外空间仅 **$O(K)$**，完全无需对全部日记排序。
- **三数取中快速排序 (`quickSort`)**：平均 **$O(N \log N)$**，空间 $O(\log N)$，适用于需要对全部检索结果完整排序的场景。

### 2.3 日记全文检索：`InvertedIndex` vs `KMP` vs `Boyer-Moore` vs `AC 自动机`
- **倒排索引 (`InvertedIndex`)**：基于 UTF-8 中文单字/双字 Bi-gram + 英文词元分词，将倒排链存入自研 `HashTable`，查询时从最短倒排链做有序交集，彻底避免对全库日记进行 $O(N)$ 线性扫描。
- **KMP**：手写最长前后缀数组（LPS），保证最坏时间 **$O(N + M)$**，不回溯主串指针。
- **Boyer-Moore-Horspool**：利用坏字符跳跃表，在长文本中平均达到亚线性 **$O(N / M)$**。
- **Aho-Corasick 自动机**：在 Trie 上构建失配指针（fail），单次扫描即可同时匹配多个关键词，复杂度 **$O(N + \sum M_i + Z)$**（适合多关键词大集合）。

### 2.4 无损压缩存储：`Huffman` 编码 vs `LZ77` 滑动窗口
- **Huffman 编码**：统计 256 字节频次，使用自研 `BinaryHeap` 构造最优前缀码树，将频次表写入文件头实现自包含无损解压，时间复杂度 $O(N + \Sigma \log \Sigma)$。
- **LZ77 滑动窗口**：使用 4095 字节历史窗口 + 最大 255 字节前瞻匹配，将重复短语编码为 `(dist, len)` 回指令牌，对包含重复句式/高频地名的长篇旅游日记具备极高压缩率。

---

### 2.5 持久化的崩溃安全性：整文件截断 → 临时文件 + 原子替换

原实现直接以 `trunc` 打开正式文件覆盖写入，一旦写到一半崩溃/断电，整份日记档案会损坏且无法恢复。
现改为三步：

```text
1) 写入 <target>.tmp 并 flush/close，任一环节失败则删除临时文件并返回失败
2) 旧文件改名 <target>.bak（旧备份丢弃，保留「上一次成功保存」的版本）
3) .tmp 改名为正式文件（同目录 rename，近似原子）
```

读取侧 `loadFromFile()` 在主文件缺失或魔数校验失败时自动回退读取 `.bak`，即「一次异常写不会丢数据」。
同样机制也应用到了用户表（`writeTextFile`），因此 `users.csv` 与 `diaries.tdat` 的写入都具备崩溃安全性。
单元测试覆盖：二次保存应产生 `.bak`；人为把主文件截断成 3 字节后仍能从备份完整恢复。

## 3. 实测单元测试与性能基准对比结果

以下数据来自本机 `Release` 编译产物 `test_member_c.exe` 的真实运行输出（全部 5 组单元测试 **100% PASS**）：

| 测试类别 | 自研算法 | 测试规模 | 实测耗时 (ms) | 关键指标 / 对比结论 |
| :--- | :--- | :--- | :---: | :--- |
| 精确标题查找 | 自研动态哈希表 `HashTable` $O(1)$ | 2000 条日记 × 2000 次查询 | **0.2624** | 命中 2000/2000，比跳表快约 **2.75×** |
| 精确标题查找 | 自研跳表 `SkipList` $O(\log n)$ | 2000 条日记 × 2000 次查询 | 0.7218 | 命中 2000/2000，支持有序遍历 |
| Top-10 推荐 | 自研最小堆局部排序 $O(N \log K)$ | 5000 条日记取前 10 | **0.0391** | Top1 热度=9998，比完全快排快约 **75×** |
| Top-10 推荐 | 自研快速排序完全排序 $O(N \log N)$ | 5000 条日记全排 | 2.9311 | Top1 热度=9998 |
| 全文检索 | 倒排索引 (`HashTable`) | 800 篇日记，关键词：`银杏 摄影` | **0.2487** | 命中 48 篇，比 KMP 快约 **5.0×** |
| 全文检索 | Boyer-Moore-Horspool | 800 篇日记，关键词：`银杏 摄影` | 0.7630 | 命中 48 篇，坏字符跳跃显著优于 KMP |
| 全文检索 | KMP 多关键词顺序匹配 | 800 篇日记，关键词：`银杏 摄影` | 1.2463 | 命中 48 篇，最坏复杂度稳定 |
| 全文检索 | AC 自动机多模式匹配 | 800 篇日记，关键词：`银杏 摄影` | 2.5756 | 命中 48 篇（含现场构建 256 转移表开销，适合固定大词库） |
| 无损压缩 | 自研 Huffman 编码 | 16,490 字节中文日记 | 0.5187 | 压缩后 11,915 B（压缩比 **72.3%**，无损校验 PASS） |
| 无损压缩 | 自研 LZ77 滑动窗口 | 16,490 字节中文日记 | **0.2985** | 压缩后 1,016 B（压缩比 **6.2%**，无损校验 PASS） |

---

## 4. 构建与用户使用说明

### 4.1 一键构建与测试（PowerShell）
```powershell
$env:PATH = "E:\Qt\6.8.3\mingw_64\bin;E:\Qt\Tools\mingw1310_64\bin;E:\Qt\Tools\CMake_64\bin;E:\Qt\Tools\Ninja;" + $env:PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="E:/Qt/6.8.3/mingw_64"
cmake --build build --parallel
.\build\test_member_c.exe
.\build\travel_diary_app.exe
```

### 4.2 Qt 6 桌面前端操作指南
1. **顶部状态栏**：可切换当前多用户身份并自定义个人兴趣标签（如 `摄影,校园,历史`）。
2. **标签 1（日记推荐与多算法检索）**：支持最小堆 Top-K 推荐、目的地倒排桶查询、精确标题查询（可切换 HashTable / SkipList）以及多关键词全文检索（可切换 倒排索引 / KMP / Boyer-Moore / AC 自动机）；点击任意条目即可阅读全文（自动 +1 浏览量热度）并提交 1.0–5.0 评分。
3. **标签 2（撰写日记与无损压缩）**：填写标题、目的地、标签、正文并添加本地照片/视频路径；点击“对比压缩效果”可实时对比 Huffman 与 LZ77 的压缩率与无损校验，发布后自动压缩持久化到 `data/diaries.tdat`。
4. **标签 3（AIGC 旅游动画工作室）**：选择任意日记与视觉风格（电影胶片风 / 水墨国风 / 赛博霓虹风）；若配置了环境变量 `LLM_API_KEY`（或界面填入 Key），将调用大模型 API 生成导演级分镜，未配置时自动启用离线智能分镜并在画布内 25fps 流畅播放，支持导出帧序列或 MP4（若本机已安装 `ffmpeg`）。
5. **标签 4（算法性能对比实验台）**：点击“立即运行全量基准测试”即可在界面实时复现全部 4 组多算法性能对比数据。
