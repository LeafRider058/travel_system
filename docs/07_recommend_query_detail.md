# 07 · 推荐、查询与周边设施模块详细设计与算法对比实验
> 主笔：成员 B｜互审：成员 A / C
> 对应课程文档第 5 项「各模块设计说明」中「推荐、查询与周边设施模块」部分

## 1. 模块职责与文件清单
成员 B 负责「数据工程 + 多用户 + 推荐 + 查询」四条线：把真实采集的景点数据洗成统一候选对象，在其上做 Top-K 推荐与多关键字检索，复用成员 A 的路网算法做周边设施查询，并用 CSV 持久化多用户。

| 子功能 | 公开接口 | 算法 / 数据结构 | 复杂度 | 源文件:行 |
| :--- | :--- | :--- | :--- | :--- |
| Top-K 推荐（默认） | `recommend(k, interest, RecommendAlgo::MinHeapTopK, stats)` | 大小为 K 的最小堆局部排序 | `O(N log K)` 时间、 `O(K)` 空间 | `src/core/recommend.cpp:114` 、 `include/ds/topk.h:90` |
| Top-K 推荐（对照一） | `recommend(k, interest, RecommendAlgo::QuickSortAll, stats)` | 三数取中快排完全排序后截断 | `O(N log N)` 平均、 `O(log N)` 栈 | `include/ds/topk.h:183` |
| Top-K 推荐（对照二） | `recommend(k, interest, RecommendAlgo::MergeSortAll, stats)` | 自顶向下稳定归并后截断 | `O(N log N)` 、 `O(N)` 缓冲 | `include/ds/topk.h:193` |
| 动态推荐 | `applyDynamicUpdate` / `bumpHeat` / `recommendFromIndex` | 索引最大堆 + `HashTable<int,int>` 槽位 | 更新 `O(log N)` 、取 Top-K `O(k log N)` | `src/core/recommend.cpp:185` 、 `include/ds/topk.h:207` |
| 单点打分 | `scoreOf(const PoiCandidate&, const UserInterest&) const` | 三因子加权线性模型 + 权重归一化 | `O(|interest.tags|)` | `src/core/recommend.cpp:86` |
| 名称前缀联想 | `autoComplete(const std::string&, int) const` | 字节边 Trie + 子树计数 | `O(|prefix| + K)` | `include/ds/trie.h:55` 、 `:94` |
| 多关键字查询 | `query(keywords, filter, limit, mode, stats) const` | 1/2-gram 倒排 + 双指针归并求交 | 与候选总量 `N` 无关 | `src/core/poi_query.cpp:317` |
| 精确 uid 定位 | `at(int uid) const` | 链地址法哈希表 | `O(1)` 平均 | `include/ds/hash_table.h:183` |
| 周边设施（线上） | `NearbyService::query(graph, pois, q, profile, stats) const` | 半径剪枝单源 Dijkstra + 局部 Top-K | `O((V+E) log V)` | `src/services/nearby_service.cpp:34` |
| 周边设施（对照） | `NearbyService::queryNaive(...) const` | 每个 POI 各跑一次 Dijkstra | `O(n·(V+E) log V)` | `src/services/nearby_service.cpp:107` |
| 多用户 | `registerUser` / `login` / `addInterest` / `recordVisit` | FNV-1a 1024 轮 + 每用户独立盐 | 均摊 `O(1)` | `src/services/user_service.cpp:209` 、 `:229` |
| 真实景点导入 | `AttractionCatalog::load(const std::string&, CatalogStats*)` | RFC 4180 引号 CSV + 双哈希索引 | `O(N)` | `src/storage/attraction_catalog.cpp:110` |
| 用户持久化 | `saveUsers` / `loadUsers` | 行式 CSV + 反斜杠转义 | `O(U)` | `src/storage/user_store.cpp:20` 、 `:36` |

**关于两套堆实现的分工**（易混点，先澄清）：`include/ds/min_heap.h` 里的 `BinaryHeap` / `selectTopK` / `quickSort` 是基于 `std::vector` 的通用版本，服务于成员 C 的日记模块；成员 B 的推荐、查询、周边三处全部走 `include/ds/topk.h` 的 `ArrayList` 版本（`selectTopKList` / `quickSortList` /
`mergeSortList` / `IndexedTopK`），这样核心链路上不出现 `std::vector` 与 `std::priority_queue`。两者算法思想一致，不复用同一份代码。统一的候选对象是 `PoiCandidate`（`include/common/poi_types.h:13`），它把「路网内置 POI」与「CSV
真实景点」抹平成同一种结构，使推荐引擎与查询引擎完全不感知数据来源；路网内置 POI 走 `PoiInfo`（`include/storage/dataset.h:21`），只在周边查询的入参处出现。

## 2. 推荐引擎
### 2.1 打分模型
三个因子各自归一到 `[0,1]` 后线性加权，权重在运行时归一化：
```text
clamp01(v)      = min(1, max(0, v))
ratingPart      = clamp01(rating / 5)
heatPart        = clamp01(log1p(heat) / log1p(heatMax))      # heatMax = 候选集最大热度
interestPart    = clamp01(命中兴趣标签数 / 兴趣标签总数)
score           = wr·ratingPart + wh·heatPart + wi·interestPart
(wr, wh, wi)    = (w_rating, w_heat, w_interest) / (w_rating + w_heat + w_interest)
```
默认权重 `rating = 0.40`、`heat = 0.40`、`interest = 0.20`（`RecommendWeights`，`include/core/recommend.h:49`）。归一化在 `normalizeWeights`（`src/core/recommend.cpp:29`）里做：负权重按 0 处理，三者之和 `<= 0` 时回落到 `0.4 / 0.4 / 0.2`。因此 UI 允许用户拖到「评分 6、热度 3、兴趣
1」这种非归一值，引擎内部仍得到合法的凸组合。热度取 `log1p` 而不是线性，是因为真实数据的热度跨度是三个数量级（浏览量 0 到十余万），线性归一化会让 Top-10 被少数超热景点完全垄断；取对数后中长尾景点才有机会进入候选。`heatMax` 在 `setCandidates` 时统计一次（`src/core/recommend.cpp:65`），是**静态基准**。兴趣匹配是**子串匹配**：
`interestHitRatio`（`src/core/recommend.cpp:46`）先看类别是否包含该标签，再看标签串是否包含；命中即计数。这里刻意不做分词，因为兴趣标签本身就是短语（「山」「博物馆」「亲子」），子串匹配在中文里足够，且 `O(|tags|)` 可解释、可复现。
### 2.2 三种取 Top-K 的实现
三条路径共用同一个比较器 `betterScored`（`src/core/recommend.cpp:23`）：分数降序，**同分按候选下标升序**。这条 tie-break 是三种算法结果能逐位一致的前提——真实数据里有大量同分（471 条里 Top-10 内部就有并列），没有确定性 tie-break 时，快排与归并的相等元素相对次序不同，
Top-10 会「看起来不一致」。
**(a) 最小堆局部排序 `O(N log K)`**
```text
heap ← 空的最小堆（堆顶 = 当前 Top-K 中最差者）
for x in items:
    if |heap| < K:  push(heap, x)
    elif better(x, top(heap)):  top(heap) ← x;  siftDown(heap)
# 出堆顺序是「由差到好」，反向填充即得降序
for i = K-1 down to 0:  out[i] ← pop(heap)
```
只维护 K 个元素，从不排序全集。`selectTopKList` 通过 `comparisons` 出参暴露比较次数（`include/ds/topk.h:90`），报告里的「比较次数」列即来源于此。
**(b) 三数取中快排 `O(N log N)`**
```text
quickSort(a, l, r):
    if l >= r: return
    mid ← (l + r) / 2
    对 a[l], a[mid], a[r] 做三次比较排序，把中位数换到 a[mid]
    pivot ← a[mid];  i ← l;  j ← r
    while i <= j:
        while better(a[i], pivot): i++
        while better(pivot, a[j]): j--
        if i <= j: swap(a[i], a[j]); i++; j--
    quickSort(a, l, j);  quickSort(a, i, r)
```
三数取中把「已按热度近似有序」的输入（推荐候选常见形态）从 `O(N²)` 拉回 `O(N log N)`。
**(c) 稳定归并 `O(N log N)`**
```text
mergeSort(a, buffer, l, r):
    if r - l < 1: return
    mid ← (l + r) / 2
    mergeSort(a, buffer, l, mid);  mergeSort(a, buffer, mid+1, r)
    i ← l;  j ← mid+1;  k ← l
    while i <= mid and j <= r:
        if better(a[i], a[j]): buffer[k++] ← a[i++]
        else:                  buffer[k++] ← a[j++]
    把两段剩余元素搬入 buffer，再整体拷回 a[l..r]
```
归并的额外价值是**稳定**：相同分数的候选保持输入顺序，行为与「最小堆 + 下标 tie-break」一致。
### 2.3 `IndexedTopK`：支持动态改分的索引堆
课程要求「推荐结果能随数据变化动态变化」。若每次浏览/评分都重排全表，一次交互就是 `O(N log N)`；5 万候选时实测 8.1 ms（见 2.5），在 UI 里会明显卡顿。因此实现了 `IndexedTopK`（`include/ds/topk.h:207`）：

- 存储：`ArrayList<Entry>` 维护**最大堆**（堆顶 = 当前最高分），`HashTable<int,int> pos_` 维护 `id → 堆数组下标`；
- `upsert(id, score)`：先 `pos_.find` 定位 `O(1)`；已存在则原地改分，再按「变大上浮 / 变小下沉」做一次 `O(log N)` 调整；不存在则尾插 + 上浮；
- `erase(id)`：把末元素搬到被删位置，同步修正 `pos_`，然后对该位置同时尝试上浮与下沉（搬来的元素可能偏大也可能偏小，两次都试才安全）；
- `topK(k)`：**拷贝一份堆数组**再弹 k 次，`O(k log N)`，不破坏原堆；
- 同分按 `id` 升序，保证 `recommendFromIndex` 与 `recommend` 的 Top-K 结果可复现。

`swapNodes` 在每次交换后同步更新两个 id 的槽位（`include/ds/topk.h:325`），这是索引堆正确性的唯一易错点：漏更新一次，后续 `upsert` 就会写到错误的槽位。
### 2.4 关键设计决定：动态更新不抬高 `heatMax_`
`applyDynamicUpdate`（`src/core/recommend.cpp:185`）只做三件事：改该候选的 `rating` / `heat`、重算它自己的分数、在索引堆里 `upsert`。**它刻意不更新 `heatMax_`**：

> 若把 `heatMax_` 抬高到新热度，那么所有**其余**候选的 `heatPart` 分母都变了，
> 它们缓存的历史分数立刻失真；要恢复一致只能对全表重算，动态更新就退化成全量重建。
> 而单点更新的一致性（其余候选次序不变）比「热度归一化基准的极值精确性」更重要——
> 后者只影响分数的绝对刻度，不影响谁排在前面。`rebuildIndex`（`src/core/recommend.cpp:226`）
> 才重新统计基准并全表重算。也就是说，动态模式下 `heatPart` 允许略大于 1（新热度超过旧 `heatMax_`），由 `clamp01` 截断；这是一个**显式接受的近似**，代价被限制在「被更新那一条的分数可能略微饱和」，换来的是 `O(log N)` 而不是 `O(N log N)`。这条取舍已写进头文件注释，避免后来者「顺手修一下」而破坏性能。

`bumpHeat(uid, delta)`（`src/core/recommend.cpp:204`）是 `applyDynamicUpdate` 的薄封装，热度下限截到 0，用于「浏览量 +1」「点赞 +1」这类高频场景。
### 2.5 推荐 Top-10 实测（三种算法对比）
测试程序 `./build/bin/test_member_b.exe`，全部用例 PASS，**3282 项断言 0 失败**。每格取 5 次重复中的最快值（规避首次缓存抖动），数据集为真实景点 471 条与合成 5000 / 50000 条。

| 数据集 | 算法 | 比较次数 | 耗时（μs） | Top1 分数 |
| :--- | :--- | ---: | ---: | ---: |
| 真实景点 471 | 最小堆局部排序 Top-K | 529 | 20.2 | 0.7854 |
| 合成 5000 | 最小堆局部排序 Top-K | 5284 | 407.0 | 0.9520 |
| 合成 5000 | 快速排序全排序 | 30438 | 727.0 | 0.9520 |
| 合成 5000 | 归并排序全排序 | 55014 | 753.0 | 0.9520 |
| 合成 50000 | 最小堆局部排序 Top-K | 50362 | 3879.0 | 0.9520 |
| 合成 50000 | 快速排序全排序 | 383672 | 8133.0 | 0.9520 |
| 合成 50000 | 归并排序全排序 | 716171 | 8432.0 | 0.9520 |

结论：

1. **比较次数**：最小堆始终是 `N + K·log₂K` 量级。5 万候选时只用了快排的 **13.1%**、归并的 **7.0%**；471 条真实数据时只用了 529 次比较。规模越大，`log K` 相对 `log N` 的优势越明显。
2. **耗时**：5 万候选 3.9 ms vs 8.1 ms，约 2.1×；因为打分阶段（`O(N)`，含 `log1p` 与字符串子串匹配）是三条路径的公共开销，排序只占一部分，所以耗时倍率小于比较次数倍率。这也是为什么进一步优化应该先做**分数缓存**（`candidateScore_` 已预留）而不是继续压排序。
3. **正确性**：三种算法 Top-10 逐位一致，`crossCheckTopK(10, interest)` 在全部数据集上返回**差异 0 处**。测试数据刻意制造了大量同分（`(i*37)%101`、`(i*31)%21` 两处取模），说明 tie-break 规则确实生效，不是「分数恰好都不同」的假一致。
4. **真实数据 Top1 = 0.7854**：471 条真实景点在默认权重、空兴趣下，Top-1（故宫）分数低于合成的 0.9520。原因是真实数据的热度分布更平（`log1p` 压缩后区分度降低），且「山」类景点的评分并非最高。这说明打分模型对真实数据没有过拟合，也说明 `heat` 权重 0.40 在真实数据上偏大，后续可按 A/B 调参（见第 9 节）。
### 2.6 动态更新的即时性验证
`testRecommendEngine` 中的断言（`tests/test_member_b.cpp:236`）：
```text
engine.rebuildIndex(interest)                     # 建立索引堆
engine.applyDynamicUpdate(295, 5.0, 999999.0)     # 把一条候选顶到最高分与最高热度
after ← engine.recommendFromIndex(1)
assert after[0].uid == 295                        # Top-1 立即变化
assert engine.applyDynamicUpdate(99999, ...) == false   # 未知 uid 返回 false
assert engine.bumpHeat(295, 1.0)                  # 热度增量更新成功
```
`recommendFromIndex` 不重扫候选集，只从堆里弹 1 次，复杂度 `O(k log N)`。测试同时验证了「索引堆里的分数 == 候选集重算的分数」这一不变量在动态更新后仍成立。

### 2.7 地区分类：先收窄候选集，再取 Top-K

471 个景点横跨 30 余个省（直辖市 / 自治区）、上百个市。改造前「Top-K 推荐」只能全国混排，
用户想看「浙江有什么」只能自己在结果表里翻。现在推荐页、查询页与实景地图（园区切换）三处共用同一套「省 → 市」分类。

#### 2.7.1 先归一化地区字段，再建目录

CSV 的 `province` / `city` 直接来自 Wikidata，写法并不统一：直辖市写成「上海市 / 上海市」，
约三分之一的行 `city` 是「区 / 县 / 镇 / 街道」，还有 132 行（含上海市内 4 条）干脆没有省市字段。
直接拿原始字段做分类，会出现三个具体问题（本轮修复的就是它们）：

| 现象 | 原因 |
| :--- | :--- |
| 推荐页选「上海市」只剩 8 条，且大半是迪士尼系游乐园 | `province == city` 时只写「上海市」，另 4 条上海景点地区为空被直接跳过 |
| 兴趣框输「上海」，榜单被迪士尼/创极速光轮/晶彩奇航占满 | 地名被当成兴趣标签参与加权；名称含「上海」的条目分数被抬高，外滩、豫园等反而排不进来 |
| 实景地图选「上海」只有 12 个校园 | 景区站点表只有 30 个旅游城市，上海一个景区站点都没有 |

`AttractionCatalog::resolveRegion()`（`src/storage/attraction_catalog.cpp`）在载入时统一：

1. **省名去后缀**：`上海市 → 上海`、`浙江省 → 浙江`、`新疆维吾尔自治区 → 新疆`、`山東省 → 山东`；
2. **市名校验**：只接受城市中心表里的地级市；`区 / 县 / 镇 / 街道 / 岛` 结尾的一律不用（避免把「西片」「坎下」这类村名当城市）；
3. **坐标反查**：省市缺失或不可信时，用内置的 190 余个城市中心点做最近邻（省内 150 km、跨省 200 km），
   只补地区标签，名称 / 简介 / 评分等原始字段不动；坐标也没有才留空；
4. **直辖市收敛**：省与市同名时只保留一级（`上海`，而不是 `上海市 上海市`）。

实测 471 条全部拿到「省 市」地区（空地区 0 条），上海从 8 条（可筛）变为 **27 条候选**；
地区下拉的省名也统一为短名，`--region=上海市` 与 `--region=上海` 等价。

#### 2.7.2 目录与三处落点

`rebuildRegionIndex()` 一次扫描拆成 `QMap<省, QMap<市, 数量>>`（界面层用 Qt 容器；核心算法库仍只用自研结构，红线不破），
建目录 `O(N)`，N = 471，实测 < 1 ms。

| 落点 | 控件 | 做法 |
| :--- | :--- | :--- |
| 推荐页 | 「地区分类」省 / 市两级下拉 | `applyRecommendRegionFilter()` 生成子集后 `RecommendEngine::setCandidates()`，再跑原来的三种 Top-K |
| 推荐页（地名直输） | 「兴趣标签」输入框 | `applyRegionKeyword()`：整词命中省市目录时自动切地区，并从兴趣标签里移除，避免地名参与加权 |
| 查询页 | 同两级下拉 | 「市优先、省兜底」写入 `QueryFilter::region`，仍是二次筛选，索引路径扫描数保持 0 |
| 实景地图 | 「当前地区」+「当前园区」 | 220 个内置园区按城市过滤；`itemData` 存真实站点号，编号按当前地区重排 |
| 周边设施页 | 「地区」+「园区」 | 同一套园区过滤（`rebuildNearbySiteCombo`），切地区即重载该城市第一个园区 |

下拉文字不带数量（340 px 窄栏会截断），数量放进状态栏与 `Qt::ToolTipRole`。实测（`--region=` / `--interest=` 预置，命令见 README）：

| 地区 | 推荐候选 | 说明 |
| :--- | ---: | :--- |
| 全部地区 | 471 | 459 条采集 + 12 条上海补充 |
| 上海 | 27 | 直辖市省 = 市，只剩一级；类别覆盖地标 / 园林 / 博物馆 / 古镇 / 寺庙，不再只有游乐园 |
| 浙江 | 25 | 区县名（西湖区、鄞州区…）已归到地级市 |
| 北京 | 23 | 同上 |
| 浙江 / 杭州 | 6 | 精确到市（西湖、西溪湿地、杭州宋城…） |

复杂度：地区过滤 `O(N·|needle|)`（子串匹配），推荐 `O(m log K)`（m 为地区内候选数），
比全国候选少一个数量级时 `log K` 的意义反而更明显。这一步刻意放在界面层：
`RecommendEngine` 只认「候选集」、不认地区，三种排序算法与索引堆的语义完全不变，
`crossCheckTopK` 在子集上仍然为 0。

#### 2.7.3 实景地图的景区站点表

原实现只有 30 个景区名 / 城市循环 3 轮，导致「有校园、没景区」的城市（上海、南京、成都、西安、武汉、广州…）
在「当前地区」下拉里只剩校园。现在 `src/storage/dataset.cpp` 拆成主表 30 条 + 扩展表 70 条
（上海 8、南京 / 成都 / 西安 / 武汉 / 广州各 4、其余省会与旅游城市 1–3 个），前 30 个编号保持不变，
100 个景区席位全部落到真实景点；上海因此有 **8 个景区 + 12 个校园 = 20 个园区**，默认打开「01. 外滩（景区）」。

对应代码：`src/storage/attraction_catalog.cpp` 的 `resolveRegion` / `shortProvince` / `normalizeCity`；
`src/ui/member_b_main_window.cpp` 的 `rebuildRegionIndex` / `fillRegionCombos` / `syncCityCombo` /
`regionFilterOf` / `applyRegionKeyword` / `locateRegion` / `applyRecommendRegionFilter` / `rebuildNearbySiteCombo`；
`src/storage/dataset.cpp` 的 `kScenicMain` / `kScenicExtra`。


## 3. 多关键字查询引擎
### 3.1 三层索引协同
| 层次 | 结构 | 承担 | 为什么是它 |
| :--- | :--- | :--- | :--- |
| 前缀层 | `ds::Trie` （字节边 + `subtreeCount` ） | 名称/英文名前缀联想、前缀计数剪枝 | 前缀共享， `countPrefix` 为 `O(|prefix|)` ，命中 5 万条也不变慢 |
| 倒排层 | `InvertedIndex` ：token → 升序 `PostingList` | 多关键字「与」查询 | 求交代价只与 posting 长度相关，与候选总量无关 |
| 定位层 | `HashTable<int,int> uidToIndex_` | uid → 候选下标 | `O(1)` ，用于结果回填与去重 |

`PostingList` 的值是**升序**`ArrayList<int>`（`include/core/poi_query.h:36`），所以求交是双指针归并而非常数级哈希探测——升序带来的好处是结果天然有序、可直接作为下一轮的输入，且求交时内存访问是顺序的。
`intersect`（`src/core/poi_query.cpp:186`）以**第一个 token 的 posting 为驱动集**，逐轮与下一个 posting 归并；某轮结果为空立即跳出。由于驱动集每轮都变小，实际代价由**最短 posting**主导，这与教科书里「以最小集合驱动」等价（这里用「首轮 + 递减」实现，省掉了预先扫描所有 posting 求最小长度的那一遍）。
### 3.2 分词：UTF-8 码点 + 1/2-gram
`splitCodepoints`（`src/core/poi_query.cpp:16`）按 UTF-8 首字节/续字节规则切码点：续字节（`(c & 0xC0) == 0x80`）直接并入当前码点，遇到首字节先结算上一个码点。ASCII 大写字母转小写，CJK 原样保留。
**分隔符只认 7 个 ASCII 字符**：空格、`\t`、`,`、`;`、`|`、`/`、`-`。中文标点（`，`、`、`、`；`）不参与切分，按普通码点进入 n-gram。这个选择是刻意的：中文标点在真实简介里出现频率低，且「按标点切」会让「北京，故宫」与「北京故宫」产生不同的 token
集合，反而降低召回；统一按码点走，两种写法都能被「故宫」命中。
`emitGrams`（`src/core/poi_query.cpp:42`）对每段文本产出**全部 1-gram 与该段内相邻 2-gram**：
```text
cps ← splitCodepoints(text)
for i in 0 .. |cps|-1:
    emit cps[i]                                  # 1-gram，保证单字查询可命中
    if i + 1 < |cps|: emit cps[i] + cps[i+1]     # 2-gram，保证多字查询的区分度
```
只做 1-gram 会让「山」命中所有含「山」的条目（噪声大），只做 2-gram 又会让单字查询失效，两者并用是中文短文本检索的常规折中。索引字段为**名称、英文名、类别、地区、标签**五路（`tokenize`，`src/core/poi_query.cpp:230`），标签按 `;` / `|` / `,` 拆成独立标签后各自建 gram。

> **一处文档与实现的偏差（如实记录）**：`include/core/poi_query.h` 的注释写「可命中名称/英文名/
> 类别/标签/简介」，但 `tokenize` 与 `matchKeywords` 实际都**没有收录 `summary` 字段**。
> 代码行为是准的（简介不参与检索），注释需要改；本文按代码行为描述。这属于注释漂移，
> 不影响功能，但会误导调用方以为「简介可搜」。
### 3.3 查询流水线
```text
query(keywords, filter, limit, mode, stats):
    if mode == LinearScan:                       # 对照组，仅用于证明索引的必要性
        for each poi in candidates: scanned++; if matchKeywords(poi, keywords): keep
    else:
        active ← 去掉空串后的 keywords
        if active 为空:                           # 全量列举场景，必须扫描，不算退化
            scanned ← N; 按 filter 全量筛
        else:
            matched ← ∅
            for each kw in active:
                grams ← |cps(kw)| == 1 ? {cps[0]} : {相邻 2-gram}
                postings ← inverted.intersect(grams)
                matched ← matched ∩ postings     # 双指针归并
                if matched 为空: break
    # 第二道关：gram 是「包含」的超集，必须回原串精确复核
    for each candidate in matched:
        if not matchKeywords(poi, keywords): continue     # 防 2-gram 误命中
        if filter != null and not matchFilter(poi, filter): continue
        keep
    # 排序：评分降序 → 热度降序 → uid 升序；limit 有效时用最小堆局部排序
    return limit > 0 ? selectTopKList(ranked, limit) : quickSortList(ranked)
```
为什么要「精确复核」：2-gram 倒排只能证明「某个二元组在文档中出现过」，无法证明它与关键字整体对齐。关键字「京故」的 2-gram 集合只有它自己，而「北京故宫」恰好含相邻对「京故」，倒排会把它判为命中——这对短语查询是误报。因此在倒排求交之后，对每个候选回原串执行一次 `containsIgnoreCase`（
`src/core/poi_query.cpp:54`）做子串精确复核，代价 `O(|text|·|kw|)`，但只作用于倒排筛出的少量候选，总量远小于全表遍历。
`matchFilter`（`src/core/poi_query.cpp:302`）实现二次筛选：类别/地区/标签子串、最低评分、最高票价（`maxTicket >= 0` 才启用，`parseTicket` 把「免费」解析为 0）、`requireHours` 只保留有开放时间的候选。筛选**不重新分词**，直接对上一轮结果集做 `O(m·|条件|)` 过滤。
### 3.4 复杂度与实测
- 建索引：`O(D·L)`，`D` 为文档数、`L` 为平均 gram 数；实测 5 万条候选建成约 `10⁵` 个 token。
- 查询：`O(Σ|posting_i|)`，与 `N` 解耦；二次筛选 `O(m·|filter|)`，`m` 为倒排命中数。
- 排序：`limit` 有效时 `O(m log limit)`，否则 `O(m log m)`。同机实测（关键字「博物馆」，5 次取最快）：

| 候选量 | 方式 | 扫描数 | 耗时（μs） | 命中 |
| ---: | :--- | ---: | ---: | ---: |
| 459 | 索引查询 | 0 | 5.0 | 36 |
| 459 | 线性扫描对照组 | 459 | 9.0 | 36 |
| 5000 | 索引查询 | 0 | 117.0 | 385 |
| 5000 | 线性扫描对照组 | 5000 | 162.0 | 385 |
| 50000 | 索引查询 | 0 | 1149.0 | 3847 |
| 50000 | 线性扫描对照组 | 50000 | 1394.0 | 3847 |

结论：

1. **扫描数恒为 0**：索引路径完全不触碰候选全集，`QueryStats::scanned == 0` 是硬断言（`tests/test_member_b.cpp:293`），这就是「复杂度不得退化为 `O(n)`」的直接证据。
2. 扫描数随 `N` 线性增长的是对照组（459 → 50000），索引组保持 0；耗时上索引组从 5 μs增到 1149 μs，增长来源是 **posting 变长与命中集合变大后的复核/排序**，不是扫描全集。
3. 两组**命中数完全相同**（36 / 385 / 3847），证明索引没有漏召回；`matchKeywords` 复核也没有误杀。命中率约 7.7%（459 中 36，5000 中 385，50000 中 3847），与合成数据 `i % 13 == 0` 的类别占比一致。
### 3.5 Trie 前缀检索实测（5 万键）
| 前缀 | 命中 | 单次耗时（μs） | 说明 |
| :--- | ---: | ---: | :--- |
| 景点 | 50000 | 0.012 | 全命中，仍与命中数无关 |
| 景点名 | 50000 | 0.019 | 前缀变长，多走 1 个字节 |
| 景点名称1 | 11111 | 0.043 | 命中收窄到 1.1 万 |

树规模：**50013 个节点、50012 条边**（5 万个键共享「景点名称」前缀，键长逐位递增）。关键点：`countPrefix` 是 `O(|prefix|)` 而不是 `O(命中数 + 子树大小)`，因为每个节点维护 `subtreeCount` 增量计数（`include/ds/trie.h:57`、`:62`：插入路径上每经过一个节点就 `+1`）。正因如此，**命中 5 万条与命中 1.1
万条的耗时只差 3.6 倍**（0.012 → 0.043 μs），差异全部来自前缀长度而非结果规模。这也是它能做剪枝的前提：`countPrefix(prefix) == 0` 的分支可以直接放弃，不需要展开子树。若改成「遍历子树计数」，5 万键的一次前缀计数就是 5 万次访问，前缀联想会退化成全表扫描。
`collectPrefix` 是 `O(|prefix| + K)`，`limit <= 0` 表示不限，`limit` 有效时提前返回（`include/ds/trie.h:155`、`:160`），因此 `autoComplete(prefix, 5)` 不会枚举整棵子树。

### 3.6 地区分类作为二次筛选

查询页的「地区分类」没有新增查询路径：省 / 市选择只是填进 `QueryFilter::region`（市优先），
走的是原有的二次筛选，因此「扫描全表次数 = 0」的结论不受影响（实现见 2.7）。


## 4. 周边设施查询
### 4.1 一次单源 Dijkstra 替代逐点 n 次
`NearbyService::query`（`src/services/nearby_service.cpp:34`）直接复用成员 A 的 `ShortestPathSolver::dijkstraRadius`（`include/core/shortest_path.h:31`）：
```text
int dijkstraRadius(NodeId source, double radiusMeters, uint8_t modeMask,
                   double clockSeconds, ArrayList<NodeId>* outNodes,
                   ArrayList<double>* outDist);
```
实现是**带半径剪枝的 Early-Exit Dijkstra**（`src/core/shortest_path.cpp:182`）：堆顶距离 `d > radiusMeters` 时直接 `break`（`:200`），半径外的节点永不扩展；结果按距离升序写入 `outNodes` / `outDist`。返回值是半径内可达节点数。拿到「节点→ 路网距离」后，用 `HashTable<NodeId, double>` 建 `O(1)` 反查（
`src/services/nearby_service.cpp:56`），再遍历一次 POI 列表：只要 `poi.nodeId` 在这个哈希表里，就说明该 POI 在半径内且可达，取出距离即可。整条链路是 **1 次 Dijkstra + 1 次 POI 遍历**。对照实现 `queryNaive`（`:107`）对每个 POI 各调一次 `solver.dijkstra(source, poi.nodeId, ...)`，复杂度
`O(n·(V+E) log V)`，`n` 为 POI 数。它只用于报告对比，不参与线上查询。
### 4.2 直线距离只做展示与下界，绝不参与排序
这是课程明确点名的红线，代码里做了三重保证：

1. `NearbyItem::roadDistance` 来自 Dijkstra 的 `dist`，`straightDistance` 来自 `graph.euclidean(source, poi.nodeId)`（`src/services/nearby_service.cpp:78`），注释写死「仅作为展示参考，绝不参与排序」；
2. 排序比较器 `closerFirst`（`:26`）只读 `roadDistance` / `rating` / `name`，签名里根本没有直线距离可用；
3. 结果里保留 `straightDistance` 是为了让**反例实验可被验证**——若哪天有人偷偷改成按直线排序，`items[0].straightDistance > items[1].straightDistance` 这条断言会立刻失败。

**反例实验**（`testStraightLineIsNotUsed`，`tests/test_member_b.cpp:399`）。自建 4 节点有向图：
```text
0 --100m--> 3 --100m--> 1        节点 1：直线 10m，路网 200m（必须绕行）
0 ----55m-------------> 2        节点 2：直线 50m，路网  55m（直达）
```
正确结果：节点 2 第一（55 m）、节点 1 第二（200 m）。关键断言：`items[0].nodeId == n2`、`items[1].nodeId == n1`、`fabs(items[1].roadDistance - 200.0) < 1e-6`，以及 `items[0].straightDistance > items[1].straightDistance`（50 >
10）——**直线更远的排在了前面**，这恰好证明排序走的是路网而不是直线。同一用例还断言 `verifyConsistency(...) == -1`，即快速实现与逐点实现结果完全一致。
### 4.3 排序规则与取 Top-K
```text
closerFirst(a, b):
    if a.roadDistance != b.roadDistance: return a.roadDistance < b.roadDistance
    if a.rating       != b.rating:       return a.rating > b.rating
    return a.name < b.name
```
三级键：真实路网代价升序→ 评分降序→ 名称字典序。第三级是**稳定性兜底**：同一栋楼里的两个洗手间路网距离可能精确相等，没有名称键时两次查询的次序会不同，UI 上表现为结果跳动。取前 K 用 `selectTopKList`（`src/services/nearby_service.cpp:84`），`limit <= 0` 时改为快排全排序（`:87`）——因为此时调用方要的是完整列表，局部排序没有意义。类别过滤在**剪枝之后**做（
`:68`），不影响距离计算，也不会让被过滤的 POI 白跑一次最短路。
### 4.4 实测（半径 600 m，站点 0 / 5 / 60）
| 站点 | 方式 | 出堆次数 | 耗时（μs） | 结果数 |
| ---: | :--- | ---: | ---: | ---: |
| 0 | 一次多源 Dijkstra | 75 | 14.0 | 10 |
| 0 | 逐点 Dijkstra | 4529 | 106.0 | 10 |
| 5 | 一次多源 Dijkstra | 69 | 9.0 | 10 |
| 5 | 逐点 Dijkstra | 4735 | 108.0 | 10 |
| 60 | 一次多源 Dijkstra | 72 | 8.0 | 10 |
| 60 | 逐点 Dijkstra | 4779 | 110.0 | 10 |

结论：

1. 出堆次数从约 4500–4800 降到 69–75，约 **1/63**；耗时从约 106–110 μs 降到 8–14 μs，约 **10×**。出堆次数降幅（63×）远大于耗时降幅（10×），因为每次 `queryNaive` 都要重建solver 的 `dist_` / `done_` 数组（`O(V)` 清零）并重新初始化堆，这部分固定开销不随出堆次数减少。
2. `verifyConsistency` 在三个站点与手绘图上均返回 **-1**，两种实现的结果条数、`nodeId` 序列、`roadDistance`（误差 `1e-6` 内）完全一致，证明剪枝没有丢节点。
3. 结果数恒为 10 是 `limit = 10` 生效；`considered`（半径内节点数）与出堆次数相等，因为 Early-Exit 的每个出堆节点都必然在半径内。

> 统计口径说明：`NearbyStats::settled` 在快速路径里赋值为 `reached`（半径内节点数），
> 而不是 Dijkstra 内部真实的 `popMin` 次数——两者在 Early-Exit 语义下相等（半径外节点在
> `d > radius` 时就被 `break` 掉，不会出堆），所以这个近似是精确的。

### 4.5 结果地图化：把「距离」画到实景地图上

周边查询的最后一步是**让数字变成看得懂的空间关系**。界面在结果表格上方放一张实景小地图
（`src/ui/nearby_map_widget.{h,cpp}`），底图不是手绘示意图，而是与导航页同源的**高德真实瓦片**：

| 元素 | 说明 |
| :--- | :--- |
| 底图 | 默认「实景」= 高德卫星影像（`style=6`）+ 40% 透明地名标注层（`style=8`）；可切「平面」= 高德矢量图（`webrd0x`） |
| 蓝色虚线圆 | 搜索半径（`radiusMeters`）；圈跑出视野时右下角注明「半径 600 m（圈在视野外）」 |
| 绿色圆点 | 查询起点（POI），名称标注在下方 |
| 彩色编号圆点 | 命中的设施，编号 = 表格排名；颜色按类别（餐饮红 / 商超橙 / 洗手间蓝 / 图书馆靛 / 医务绿 / 停车灰） |
| 蓝色虚线 | 起点 → 第一名设施的直线，用于对比「直线距离」与「路网距离」（白色描边打底，影像上也看得清） |
| 左下比例尺 / 右下半径 / 右上指北针 | 直接读出图上 1 段线代表多少米 |

底图与坐标系复用了抽出来的公共模块 `src/ui/map_tiles.{h,cpp}`：站点中心经纬度表、
WGS-84 → GCJ-02 纠偏、经纬度 ↔ 分数瓦片坐标、瓦片 URL 与 `cache/tiles` 磁盘缓存。
导航页（`MapView`）与小地图现在共用同一份实现，缓存可以互相命中（同一块瓦片只下一次）。

三处实现取舍：

1. **层级跟着设施分布走，不跟着半径走。**取「命中设施到圆心的最远距离 × 1.25」作为半视野，
   再反算一个「最细但不撑破画布」的高德层级（13–18 级），瓦片按 1:1 像素贴，保证清晰不糊。
   校园只有两三百米见方，若死按 600 m 半径铺满，街道会缩成一小团。
2. **重合点螺旋展开 + 标签避让。**多个设施常挂在同一个路口，或彼此只差十几米。
   绘制时若与已有点位相距不足 20 px，就沿小螺旋按序错开；文字标签再与所有已占矩形做一次碰撞检测，
   放不下就只保留编号（表格里能查到全名），标签统一加半透明白底，压在卫星影像上也读得清。
3. **无网不等于空屏。**瓦片过半到位就先切实景（不等最后几块），整轮基本失败则自动回退到
   离线路网示意图，并在左上角标明「实景底图不可用 · 已切换离线示意」，课堂演示不会开天窗。
   加载途中显示「正在加载实景底图…」，避免用户误以为是灰屏。

交互上做了**双向联动**：点地图上的编号圆点会选中并滚动到对应表格行；点表格行则高亮地图上的圆点
（放大 + 蓝色光晕），方便「从数字找位置」和「从位置找数字」。

> 演示脚本（`--demo`）截图前会额外等 1.8 s，让异步瓦片落地；真实使用时界面不阻塞，
> 底图到了自动刷新。

## 5. 多用户与持久化
### 5.1 `UserRecord` 与密码摘要
`UserRecord`（`include/services/user_service.h:46`）字段：`uid`、`name`、`passwordHash`、`salt`、`interestTags`（`ArrayList<std::string>`）、`favorites`（`ArrayList<int>`，POI uid）、`history`（`ArrayList<int>`，最近浏览在前，上限 20）。密码不落明文，做法是「每用户独立盐 + 迭代哈希」：
```text
salt        = hex( fnv1a(name) XOR (uid * 0x9E3779B97F4A7C15) )        # makeSalt
digest      = fnv1a(salt + password)
repeat 1024:  digest = fnv1a(toHex(digest) + salt)                     # 迭代 1024 轮
passwordHash = toHex(digest) + toHex( fnv1a(salt + toHex(digest)) )    # 32 hex 字符
```
盐由 `name` 与 `uid` 混合，同一用户名在不同 uid 下盐不同，因此「同名不同库」无法用彩虹表一次性反查。1024 轮迭代把单次 FNV 的吞吐拉低到约 0.1 ms/次量级，使离线暴力枚举的成本上升三个数量级；轮数是可调常量（`src/services/user_service.cpp:202`），将来提高强度只需改这一处并重建种子账号。摘要输出固定 32
个十六进制字符，因此 CSV 里不会出现任何明文口令——测试断言 `alice->passwordHash.find("pass1234") == npos` 且 `size() >= 32`（`tests/test_member_b.cpp:478`）。登录失败统一返回 `kBadCredentials`，不区分「用户不存在」与「密码错误」，避免用户名枚举。
### 5.2 CSV 行格式与转义
```text
# uid,name,password_hash,salt,interest_tags,favorites,history,role
1,xiaoyu,bd5230d35333e229f79153a2bfb57c1b,c53c06a6ff2f69d1,山|湖泊,5|6,0|10|5,admin
```
- 首行 `#` 开头为注释，`loadCsvLines` 直接跳过（`src/services/user_service.cpp:391`）；
- 列表字段用 `|` 分隔；`favorites` / `history` 是 int 列表，解析时去重；
- 字段内的 `,` `|` `\` `"` 四个字符前加反斜杠转义（`escapeField`，`:105`），解析时成对还原（`unescapeField`，`:116`）；`splitEscaped`（`:67`）按**未转义**的分隔符切分，转义序列原样保留给 `unescapeField`；
- `loadCsvLines` 先 `clear()` 再逐行解析，`uid <= 0`、name 空、hash 空的行被跳过；`nextUid_` 取「已有最大 uid + 1」，因此恢复后新注册用户不会与旧 uid 冲突（测试断言 `fresh > id2`，`tests/test_member_b.cpp:521`）。
### 5.3 `loadUsers` 的边界语义
`loadUsers`（`src/storage/user_store.cpp:36`）在文件不存在或读空时**返回 0 且不清空已有用户**（`:44` 的注释与 `return 0`）——这与「载入成功则整体替换」形成对照：
```text
文件不存在 / 为空  → 返回 0，service 保持原状（不清空）文件存在且有有效行 → loadCsvLines 先 clear()，语义为整体替换，返回载入条数
```
测试用 `loadUsers(&keep, "no_such_dir/no_such_file.csv", &error) == 0` 且 `keep.userCount() == before` 验证（`tests/test_member_b.cpp:882`）。这个语义是为 UI 服务的：启动时若用户文件缺失，应保留内存中的默认账号继续可用，而不是把界面变成空列表。
### 5.4 实测
同机 `Release` 构建：

- 注册 1000 人：**92458 μs**，即 **92.46 μs/人**（主要成本是 1024 轮 FNV 迭代）；
- 登录 1000/1000 成功，即摘要比对全部命中；
- `data/users/users.csv` 共 **12 个用户**，全部有兴趣画像与收藏，均可用演示口令 `demo1234` 登录；
- 文件往返（`saveUsers` → `loadUsers`）无损：hash / salt / 兴趣数 / 收藏数 / 历史数逐一相等（`tests/test_member_b.cpp:866`）。

### 5.5 身份层：从「某个 Tab 的成员」到「全局唯一真相」

早期版本的登录是座孤岛：`UserService` 与 `currentUserId_` 只活在「多用户」这一页，
切到导航、日记、AI 页系统就不知道你是谁；同时还有三个语义漏洞：

1. 启动时直接 `currentUserId_ = users_[0].uid`，用户什么都没做就已经是 xiaoyu；
2. 账号表点任意一行就切换身份，状态栏还老实写着「未切换口令」，管理员权限可被一键绕过；
3. 改角色 / 改兴趣后必须手动点「保存到 users.csv」，不点就丢。

现在新增 **`src/ui/user_session.{h,cpp}`** 作为身份中枢（`UserSession : QObject`）：

| 职责 | 说明 |
| :--- | :--- |
| 唯一身份 | 持有 `UserService*` 与 `currentUid_`，侧栏账号卡、账号页、个人中心都从这里取 |
| 权限判断 | `isAdmin()` / `setRole()` / `resetPasswordFor()` / `removeUser()` 在本层校验「调用者是否为管理员」，服务层只做数据 |
| 自动落盘 | 注册、改密、角色变更、删除、画像/收藏变化后立即 `persist()`，不依赖「保存」按钮 |
| 广播 | `currentUserChanged(int)` / `usersChanged()` / `profileChanged(int)`，界面据此刷新 |
| 登录节流 | 同一用户名连续 5 次口令错误锁定 30 秒（内存计数），返回「还可尝试 N 次」 |

启动改为**游客态**：需要身份的操作会明确提示去登录，个性化推荐回落为「评分 + 热度」排序。
「记住账号」用 `QSettings`（`TravelAI/ZhiYou`）保存一枚**免登录令牌**（不保存明文口令），
下次启动自动恢复身份；令牌如何派生、何时失效见 5.10。

侧栏底部新增账号卡（首字母渐变头像 + 名字 + 角色），点击直达个人中心；
`--login=user:password` 与 `--page=N` 只用于演示与自动化验收，仍然走完整口令校验。

### 5.6 登录 / 注册：独立界面

登录表单最初嵌在「多用户与兴趣画像」页右栏，账号总览与登录框互相抢空间：新用户第一眼看到的是别人的账号表，
不是「登录」。现在它是**一整块独立界面** `src/ui/auth_page.{h,cpp}`：

```text
┌────────────────────────┬──────────────────────────────┐
│ 品牌面板（深色渐变）    │  白色卡片                     │
│ 智游 · TravelAI        │  欢迎回来                     │
│ 把每一次出行…           │  [ 登录 ][ 注册新账号 ]  ← tab │
│ · 身份即画像            │  当前身份：游客…              │
│ · 收藏与足迹跨设备      │  用户名 / 口令（显示切换）     │
│ · 断网也能用            │  行内红字错误 + 红框           │
│                        │  [ 登录 ]  填入演示账号        │
│                        │  先逛逛（游客身份）            │
└────────────────────────┴──────────────────────────────┘
```

| 项 | 改造前 | 改造后 |
| :--- | :--- | :--- |
| 位置 | 账号页右栏的两张 `QGroupBox` | **独立整屏页面**，顶层 `QStackedWidget` 的 0 号页；主界面是 1 号页 |
| 入口 | 只有账号页能看到 | **启动门**：未登录启动直接进登录页；账号页「去登录 / 注册」、个人中心未登录引导、侧栏账号卡（游客态）都回到这里 |
| 游客 | 需要先在账号页找到登录框 | 登录页底部「先逛逛（游客身份）」一键进主界面；从主界面回来时该按钮变「返回主界面」 |
| 分栏 | 登录卡 + 折叠注册 | **登录 / 注册两个 tab**，切换即换表单，不再折叠展开 |
| 报错 | 左栏底部 11px 灰字 | 表单内**红色行内错误** + 输入框红边框，失败自动清空并聚焦口令 |
| 回车 | 只有口令框绑定 | 用户名回车 → 未填口令则跳口令框，否则直接登录；注册两框逐级流转 |
| 口令可见 | 无 | 「显示 / 隐藏」切换按钮（登录与注册各一个） |
| 注册 | 单框 + 无校验 | **确认口令** + 口令下限 6 位 + 用户名输入时即时判断「已被占用 / 可用 / 将成为首位管理员」 |
| 演示 | 分组标题里硬编码 `demo1234` | 「填入演示账号」链接，只填不代办登录 |
| 记住 | 无 | **记住账号（下次自动登录）**：本机存免登录令牌，不存明文口令；取消勾选即清除 |

账号页右栏随之退化为**账号摘要卡**（头像 / 名字 / 角色 / 兴趣·收藏·足迹计数 + 「切换 / 注册其他账号」+「退出登录」），
账号总览重新占满左栏 —— 登录界面不再与账号表抢位置。

两个实现细节值得记：

1. **登录逻辑只有一份**：`AuthPage` 不碰 `UserService`，所有校验（本地 FNV-1a / 服务器 PBKDF2）都走
   `UserSession::login`。为此把原先散在 `MemberBMainWindow::onLogin / onRegister` 里的服务器分支下沉到
   `UserSession`（`setRemoteStore` + `pullRemoteProfile`），否则独立页与账号页会各有一套状态。
2. **单模块兜底**：`--module=memberb` 单独运行时没有外壳，`setAuthLauncher` 为空，
   账号页的「去登录」改为用同一份 `AuthPage` 弹模态对话框，避免出现「窗口里没有登录入口」。

样式上踩了个典型坑：给容器调用不带选择器的 `setStyleSheet("background:#f4f7fb;")`，Qt 会把这条规则
传播到**所有子控件**，登录按钮的全局蓝色渐变被一起擦成透明（按钮看起来"消失"）。改成
`QWidget#AuthBody { … }` 作用域选择器后才正常。

### 5.7 个人中心与账号治理

新增第 6 个导航页 `src/ui/personal_center_page.{h,cpp}`：

- **身份卡**：圆形渐变头像（按 uid 轮换配色）、用户名、角色徽标、uid / 兴趣 / 收藏 / 足迹统计；
- **四张统计卡** + **个人资料**（账号、角色、当前画像）+ **兴趣画像编辑**（添加即保存，双击删除）；
- **安全设置**：原口令 / 新口令 / 确认新口令 → `changePassword`，成功后**换盐重算摘要**并立即写盘，
  因此「同一口令改两次」得到的摘要也不同（`tests/test_core.cpp` 的 `[12]` 有断言）；
- **我的收藏 / 我的浏览足迹**：POI uid 经 `AttractionCatalog::byUid` 翻成名字，双击跳转景点详情；
- **用户管理（仅管理员）**：整表列出 uid / 用户名 / 角色 / 兴趣收藏 / 足迹，支持
  「设为管理员」「降为普通用户」「重置选中账号口令」「删除选中账号」；普通用户看得到列表但按钮禁用，
  并显示一行橙色说明。

服务层相应补齐三个方法（`include/services/user_service.h`）：

| 方法 | 语义 | 边界 |
| :--- | :--- | :--- |
| `changePassword(uid, old, new)` | 校验旧口令后换盐重算 | 旧口令错 → `kBadCredentials`；新口令 < 6 位 → `kInvalidInput` |
| `resetPassword(uid, new)` | 管理员强制重置，不校验旧口令（权限在 `UserSession` 判断） | uid 不存在 → `kNotFound` |
| `removeUser(uid)` | 删除并**重建**用户名 / uid 索引 | 拒绝删除最后一个管理员；不能删当前登录账号（UI 层拦截） |

口令下限统一为 `UserService::kMinPasswordLength = 6`，注册与改密共用同一常量。

### 5.8 变更即落盘
所有写路径最终都汇到 `UserSession::persist()` → `ts::saveUsers()` → `writeTextFile()`（`.tmp` → 刷盘 → `.bak` 轮转 → `rename`）。
账号页保留的「立即保存到 users.csv」退化为管理员的**显式确认**入口，旁边标注「变更已自动落盘」；
普通用户不再需要（也无法）手动整表写盘。

### 5.9 与服务器存储并存时的身份语义

账号/画像/收藏/足迹存在两条通道，启动时 `RemoteStore::probe()`（`GET /api/health`，3 s 预算）决定主通道：

| 状态 | 判定 | 登录由谁校验 | 写操作 |
| :--- | :--- | :--- | :--- |
| 服务器优先 | 探活成功（`remoteReady_ = true`） | 服务器 `POST /api/login`，PBKDF2 + 令牌 | 先推服务器，成功后写本地 CSV 快照 |
| 离线回退 | 探活失败 / 断网 | 本地 `UserService`（FNV-1a + 每用户盐） | 只写本地 CSV，`data/users/users.csv` 即真相 |

`UserSession::setRemoteBacked(true)` 会在**服务器托管时关闭本地账号治理**，避免本地改动与服务端不一致
（独立登录页此时也会在卡片下方显示一行橙字提示「账号由服务器托管」，见 5.6）：

- 个人中心的「修改口令」输入与按钮禁用，管理员按钮（设/降角色、重置口令、删除）全部禁用；
- 显示橙色说明「账号表由服务器托管：角色与口令请在服务端管理。本地只能同步兴趣画像、收藏与足迹。」；
- 兴趣画像、收藏、足迹仍可编辑 —— 它们走 `pushInterests / pushFavorite / pushVisit`，是**本人数据**而不是账号表。

另外修了一处错误翻译：`RemoteStore::request()` 原先把 `QNetworkReply` 的 4xx 一律当网络故障，
口令错误会显示成 `http://…:8710：Host requires authentication`。现在只要**收到了 HTTP 状态码**就把
状态码与 JSON 错误体交还调用方（`probe` / `login` / `registerUser` 等 17 处调用点本来都检查了 `status != 200`），
因此错误口令显示的是服务端文案「用户名或密码错误」，只有真连不上才报主机与超时。

### 5.10 记住账号：同一设备下次自动登录

勾选「记住账号」后，登录成功会写一枚**免登录令牌**到本机 `QSettings`（`TravelAI/ZhiYou`，Windows 下即注册表
`HKCU\Software\TravelAI\ZhiYou`），下次启动 `UserSession::tryAutoLogin()` 恢复身份；统一外壳检测到已登录便直接进主界面，
不再经过启动门。

令牌不是口令，也不是口令摘要：

| 通道 | 令牌是什么 | 启动时如何验证 | 失效条件 |
| :--- | :--- | :--- | :--- |
| 本地 CSV | `SHA-256(本机密钥 \| 账号表路径 \| uid \| 用户名 \| 盐 \| 口令摘要)` | 用当前 `UserRecord` 重算并比对 | 改口令（`deriveSalt` 换盐）→ 摘要变 → 不匹配；换账号表 / 换设备 → 不匹配 |
| 服务器托管 | 服务端签发的 Bearer token（HMAC，30 天） | 带令牌请求 `GET /api/users/<uid>`，能读到本人资料才算有效 | 服务端 30 天到期、账号被删、角色/资料不存在 |

几条边界：

1. **明文口令从不落盘**：`QSettings` 里只有令牌、uid、用户名与到期时间（30 天，与服务器一致）；
   本机密钥同样只存本机，令牌无法从 `users.csv` 单独伪造，也不能复制到另一台设备直接用。
2. **显式退出会撤销**：`UserSession::logout()` 先 `forgetRememberedAccount()` 再清身份，避免「关掉窗口再打开又自动进去」。
3. **服务器不可达时不降级**：若令牌是服务器令牌而本次探活失败，`tryAutoLogin` 返回 false 并**保留**记录，
   本次走登录页（绝不拿本地快照顶替服务端校验）；令牌本身失效（401/404）才会删除记录。
4. **本地记录不能绕过服务器**：服务器托管时，本地令牌一律不自动登录。
5. 改密成功后若本机记着账号，会立即重签一枚新令牌（旧令牌因换盐已失效）。

验收命令（`--remember` 等价于勾选，`--forget-login` 清记录）：

```bash
# 1) 本地模式登录并记住
./travel_system.exe --server=http://127.0.0.1:9 --login=xiaoyu:demo1234 --remember --page=1 --shot a.png
# 2) 再启动一次：应直接进入主界面（左侧账号卡 xiaoyu，顶部「已登录」）
./travel_system.exe --server=http://127.0.0.1:9 --page=1 --shot b.png
# 3) 清理，回到启动登录页
./travel_system.exe --forget-login --shot c.png
```

服务器模式同理（去掉 `--server` 即可）：第一次 `--login --remember`，第二次直接启动会带 Bearer token
请求 `/api/users/<uid>` 验证后恢复身份。演示登录（`--login` 不带 `--remember`）不会留下令牌，
避免自动化验收污染本机状态。


## 6. 模块集成说明
`ts_recommend_core` 静态库由 **7 个 `.cpp` **组成（`CMakeLists.txt:63`）：
```text
src/core/recommend.cpp           Top-K 推荐与动态索引堆
src/core/poi_query.cpp           Trie + 倒排索引多关键字查询
src/services/nearby_service.cpp  周边设施查询（复用 ts_core 的 dijkstraRadius）
src/services/user_service.cpp    多用户、兴趣画像、收藏与历史
src/storage/csv_reader.cpp       RFC 4180 引号 CSV 解析
src/storage/attraction_catalog.cpp  真实景点目录导入
src/storage/user_store.cpp       用户 CSV 持久化
```
依赖方向：`ts_recommend_core` **PUBLIC 链接 `ts_core` **（`CMakeLists.txt:75`），因为周边查询要用 `ShortestPathSolver` 与 `DirectedGraph`；反向不成立，`ts_core` 不认识推荐/查询/用户任何概念。头文件目录统一为 `include/`，因此包含写法是 `"core/recommend.h"` 而不是相对路径。两个可执行目标：

| 目标 | 源文件 | 用途 |
| :--- | :--- | :--- |
| `test_member_b` | `tests/test_member_b.cpp` | 9 组单元测试 + 4 组基准，3255 项断言 |
| `seed_users` | `tools/seed_users.cpp` | 生成 `data/users/users.csv` 初始账号（演示口令 `demo1234` ） |

构建命令（Git Bash）：
```bash
export PATH="/d/Qt/Tools/CMake_64/bin:/d/Qt/Tools/Ninja:/d/Qt/Tools/mingw1310_64/bin:$PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64" -DCMAKE_CXX_COMPILER="D:/Qt/Tools/mingw1310_64/bin/g++.exe"
cmake --build build --target test_member_b seed_users
./build/bin/test_member_b.exe
```
`ts_recommend_core` 不依赖 Qt，即使 `TS_BUILD_GUI=OFF` 也能独立构建与测试。GUI 目标 `travel_system` **直接链接 `ts_recommend_core`**（`CMakeLists.txt` 的 `target_link_libraries(travel_system PRIVATE ts_core ts_recommend_core travel_diary_core ...)`），界面窗口 `src/ui/member_b_main_window.cpp` 通过 `"core/recommend.h"` 等头文件调用本模块。

### 6.1 界面接入（成员 B 的 Qt 窗口）

`travel_system.exe --module=memberb` 启动 `travel::ui::MemberBMainWindow`，四个 Tab 与后端一一对应：

| Tab | 界面职责 | 调用的后端 |
| :--- | :--- | :--- |
| ① Top-K 推荐 | 兴趣标签、K、算法选择；表格展示排名/名称/类别/地区/得分/评分/热度 | `RecommendEngine::recommend` + `crossCheckTopK` + `rebuildIndex` / `recommendFromIndex` / `bumpHeat` |
| ② 多关键字查询 | 关键字 + 类别/地区/标签/最低评分/最高票价/只保有开放时间 + 返回上限 + 索引/线性模式 | `PoiQueryEngine::query` / `autoComplete` / `trieNodeCount` / `tokenCount` / `postingCount` |
| ③ 周边设施 | 站点、起点、半径、类别、通行方式、时刻、返回 K | `RouteService::selectSite` + `NearbyService::query` |
| ④ 多用户与兴趣画像 | 账号列表、注册、登录/退出、兴趣标签增删、收藏、浏览历史、保存到 CSV | `UserService`（注册/登录/画像/收藏/历史）+ `saveUsers` / `loadUsers` |

界面层**不含任何排序或检索算法**，只做参数收集、结果搬运与展示，保证课程考核的算法全部落在 `src/core/` 与 `src/ds/` 中。演示与自检可用：

```bash
./build/bin/travel_system.exe --module=memberb --demo --shot-dir shots/
```

该命令依次驱动四个 Tab（生成推荐 → 热度动态更新 → 关键字查询与前缀联想 → 校园站点周边查询 → 登录 xiaoyu），并把每页截图写入 `shots/`，用于报告配图与回归自检。

## 7. 测试用例清单
`tests/test_member_b.cpp` 共 9 个测试函数，主函数按序调用后执行 4 组基准（`benchmarkRecommend` / `benchmarkQuery` / `benchmarkNearby` / `benchmarkTrieAndUsers`）。全部用例 PASS，**3282 项断言 0 失败**。

| 测试函数 | 覆盖点 | 关键断言 |
| :--- | :--- | :--- |
| `testTrie` | 空树、精确查找、前缀计数、前缀枚举、 `limit` 生效、重复插入覆盖、空键 | `countPrefix("故宫") == 2` ； `taken == 2` ；覆盖后 `size()` 不变而值变为 30 |
| `testTopKAndIndexedHeap` | 三种排序结果一致、 `k <= 0` 、 `k > N` 、索引堆改分/删除 | 2000 条含大量同分； `topk[i].id == quick[i].id` （前 10）； `erase(3)` 后再删返回 false |
| `testRecommendEngine` | 三种算法一致、单调性、兴趣加权、动态更新、未知 uid | `crossCheckTopK(10, interest) == 0` ； `hitScore > missScore` ；更新后 `after[0].uid == 295` |
| `testQueryEngine` | 索引 vs 线性一致、多关键字「与」、二次筛选、前缀联想、类别 Top-K、空/未知关键字 | `stats.scanned == 0` ；「山 + 山东」只命中泰山；空关键字返回全量 10 条 |
| `testNearbyService` | 距离升序、半径约束、与逐点实现一致、类别过滤、半径 <= 0、非法起点 | `fast[i-1].roadDistance <= fast[i].roadDistance` ； `verifyConsistency(...) == -1` ；非法入参返回空 |
| `testStraightLineIsNotUsed` | 构造「直线近 / 路网远」反例 | `items[0].nodeId == n2` 、 `items[1].roadDistance ≈ 200` 、 `items[0].straightDistance > items[1].straightDistance` |
| `testUserService` | 注册/登录/重名/弱口令、密码不落明文、兴趣、收藏、历史去重、序列化往返 | `alice->passwordHash.find("pass1234") == npos` ； `history.size() == kHistoryLimit` ；恢复后 `login` 成功且新 uid 不冲突 |
| `testAttractionCatalog` | 真实 CSV 载入、字段完整性、地区归一化、 `byQid` 定位、评分域、开放时间/门票计数、直接驱动推荐与查询 | `catalog.size() >= 200` ； `first.region == "北京"` ；上海候选 `>= 15` 且含「外滩」； `poi.rating ∈ [3.0, 5.0]` （471 条逐条）； `qstats.scanned == 0` |
| `testUserStoreFile` | 12 个账号全部可登录、文件无明文、往返无损、故障路径不清空 | `loaded >= 10` ； `raw.find("demo1234") == npos` ；每个用户 Top-5 至少一条命中兴趣； `loadUsers` 失败时 `userCount()` 不变 |

`testAttractionCatalog` 与 `testUserStoreFile` 的断言量最大：前者对 471 条逐条校验评分域、热度非负与地区非空（约 1400+ 项），后者对 12 个用户逐一登录 + 5 个字段的往返比对。3282 这个总数主要由这两条数据驱动的循环贡献。两个测试在找不到数据文件时打印 `[SKIP]` 而不是失败（`findDataFile` 会尝试 `""`、`"../"`、
`"../../"`、`"D:/travel_system/travel_system/"` 四个前缀），这样在 `build/` 目录直接运行时也能定位到仓库根的数据，同时不把「缺数据」误判成「代码错」。

## 8. 边界条件汇总
| 场景 | 涉及模块 | 期望行为 |
| :--- | :--- | :--- |
| 空候选集 | `RecommendEngine::recommend` | 返回空， `AlgoStats` 归零 |
| `k <= 0` | `recommend` / `selectTopKList` / `IndexedTopK::topK` | 返回空 |
| `k > N` | 同上 | 自动收敛为 `N` ，返回全部并按序排列 |
| 权重全 0 或为负 | `normalizeWeights` | 回落到 `0.4 / 0.4 / 0.2` ，不产生除零 |
| `heatMax == 0` | `scoreOf` | 热度项按 0 处理，分数退化为评分 + 兴趣 |
| 兴趣标签为空 | `interestHitRatio` | 兴趣项为 0，不影响其余两项 |
| 未知 uid 动态更新 | `applyDynamicUpdate` / `bumpHeat` | 返回 `false` ，索引堆不变 |
| 空索引查询 | `PoiQueryEngine::query` | 返回空（ `tokens` 为空直接 `return` ） |
| 空关键字列表 | `query` （Indexed） | 退化为全量列举 + 过滤， `scanned == N` ，属显式允许的场景 |
| 未知关键字 | `query` | posting 缺失 → 结果为空 |
| `filter` 全空 | `matchFilter` | 视为不过滤，全部保留 |
| `maxTicket < 0` | `matchFilter` | 票价条件不启用 |
| `limit <= 0` | `query` / `autoComplete` | 不限制条数（ `autoComplete` 返回整棵子树，正常调用应给正数） |
| 空图 / `graph_ == nullptr` | `dijkstraRadius` | 返回 0， `outNodes` 清空 |
| 起点非法 | `NearbyService::query` | 返回空， `NearbyStats` 归零 |
| `radiusMeters <= 0` | `query` / `queryNaive` | 返回空 |
| 不连通 POI | 周边查询 | 不进 `nodeDistance` 哈希表，天然被排除 |
| 起终点相同 | 周边查询 | 距离 0，排在最前 |
| 同名重复注册 | `registerUser` | 返回 `kDuplicateUser` |
| 空用户名 / 密码 < 4 位 | `registerUser` | 返回 `kInvalidInput` |
| 登录用户不存在 / 密码错 | `login` | 统一 `kBadCredentials` （不区分，防枚举） |
| 兴趣标签重复添加 | `addInterest` | 返回 `true` 且不产生重复项；超过 12 个返回 `false` |
| 浏览历史超过 20 条 | `recordVisit` | 截断最旧，重复浏览去重后置顶 |
| 用户文件不存在 | `loadUsers` | 返回 0，**不清空**已有用户 |
| 用户 CSV 行字段不足 7 列 / uid 非法 | `loadCsvLines` | 跳过该行，继续解析 |
| 景点 CSV 缺 `name` 列 | `AttractionCatalog::load` | 返回 `false` ，目录保持为空 |

## 9. 已知限制与改进方向
1. **评分是热度的单调映射，不是真实点评分。**`data/raw/attractions.csv` 没有可靠的评分字段，`scoreFromPopularity`（`src/storage/attraction_catalog.cpp:103`）把 `popularity_score`（0–100）线性映射到 `[3.0, 5.0]`：`3.0 + 2.0 · popularity / 100`。这个映射是**单调**的，因此不改变按评分的相对次序，但会让所有景点看起来都是「3
   分以上」。数据字典与 UI 均已标注「评分来源：热度映射」，不冒充真实点评分。改进方向：接入大众点评/携程类评分，或把 `popularity_score` 换成贝叶斯平均（`WR = (v/(v+m))·R + (m/(v+m))·C`），对小样本景点做收缩。

2. **开放时间与门票覆盖率极低。**原始采集 459 条中仅 **3 条**有开放时间、**0 条**有门票（补充的 12 条上海景点另带 12 条开放时间与 12 条门票，合计 15 / 471、12 / 471）。原因是维基百科 infobox 模板不统一：中文维基的景区条目普遍不写 `opening_hours`，而 `ticket` 字段多数为空或写在正文里。直接后果是 `QueryFilter::requireHours` 几乎筛不出结果、`maxTicket` 条件基本失效。改进方向：用规则从
   `summary` 抽取「8:00-17:00」「门票 60 元」这类片段，或引入结构化数据源（如景区官网、文旅部公开数据）。当前**不做臆造填充**，`AttractionCatalog` 在字段缺失时保持空值并在 `CatalogStats` 里计数上报。

3. **兴趣匹配是子串匹配，未做同义词与 embedding 扩展。**`interestHitRatio` 只判断「类别/标签串是否包含兴趣标签」，因此「博物馆」命中「博物馆」但不命中「博物院」，「山」命中「黄山」但也命中「山东」（后者是地区名误命中）。改进方向：建立同义词表（博物院→博物馆、地质公园→自然保护）、或对标签做
   embedding 近邻扩展；同时给类别与标签不同权重，降低地区名误命中。

4. **中文 2-gram 倒排的索引体积约为原文字节的 2–3 倍。**原因是一段 `L` 个码点的文本会产出 `L` 个 1-gram 与 `L-1` 个 2-gram，每个 token 都是独立的 `std::string` 键（中文 2-gram 占 6 字节 +`HashTable` 节点头），且 posting 还要再存一份候选下标。 5 万条候选时 token 数达 `10⁵` 量级。改进方向：①
   只对名称/类别建 2-gram，对长文本（简介）用 1-gram 或词级索引；② 把 token 编码成 `uint32`（两个 UTF-8 码点打包）而非 `std::string`，可省掉大部分字符串开销；③ posting 改用差值 + varint 压缩，倒排体积能再降一个数量级。

5. **动态更新的归一化基准是冻结的。**见 2.4：`heatMax_` 不在 `applyDynamicUpdate` 中更新，极端情况下（新热度比旧 `heatMax_` 大很多）被更新那条的 `heatPart` 会 `clamp01` 到 1，分数略微饱和。这是**有意的性能取舍**，`rebuildIndex` 会修正。若要既精确又 `O(log N)`，可改用「分位数基准 +
   周期性重算」，或把 `log1p(heat)/log1p(heatMax)` 换成 `heat/(heat + c)` 这类**与极值无关**的饱和函数——后者是更彻底的解法，但会改变分数分布，需要重新标定权重。

6. **查询引擎不支持否定词与短语（phrase）语义。**所有关键字是「与」，2-gram 求交后再回原串复核，能保证「字都出现过」但不保证「按顺序连续出现」（`matchKeywords` 的 `containsIgnoreCase` 是子串匹配，实际上是能保证连续性的，但对多关键字组合没有位置约束）。改进方向：为多关键字加 phrase 查询（记录
   2-gram 的位置偏移）、支持 `-keyword` 排除语法。

7. **多用户模块不是安全实现。**FNV-1a 不是密码学哈希，1024 轮迭代只能提高暴力成本，不能抵抗 GPU 并行与针对性优化。课程不考核密码学，但如果要上线，必须换成Argon2 / bcrypt / scrypt，并把盐与轮数写进文件头以支持平滑升级。
