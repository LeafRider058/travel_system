# 03 · 数据结构说明与数据字典

> 主笔：成员 B｜互审：成员 A / C
> 对应课程文档第 4 项「数据结构说明与数据字典」

## 1. 数据分层总览

系统里的「一个景点」在三个层次上有三种形态，三者之间是**单向派生**关系：磁盘上的原始 CSV 是唯一事实源，
内存模型是它的规范化投影，图结构则只吸收与「能不能走到」相关的部分。

```text
[L0 原始数据层]
  data/raw/attractions.csv 471x18   data/users/users.csv 12x8   data/users/avatars/*.png
  attractions_sparql.json / attractions_enrich.json / attractions.meta.json
  站点路网 CSV  nodes.csv / edges.csv（契约见 2.3）
        |  AttractionCatalog::load / UserStore::loadUsers / Dataset::loadNodesCsv
        v
[L1 内存模型层]
  PoiCandidate  推荐 / 检索 / 周边查询的统一候选对象
  UserRecord    账号 + 兴趣画像 + 收藏 + 浏览历史
  PoiInfo       站点内 POI，绑定到路网节点
        |  buildSite / setCandidates / PoiQueryEngine::build / rebuildIndex
        v
[L2 结构与索引层]
  DirectedGraph 链式邻接表   Trie 前缀   InvertedIndex 倒排
  HashTable 键值索引         IndexedTopK 最大堆 + 槽位哈希
        |  只读快照
        v
[L3 结果视图层]  RecommendItem / NearbyItem / RouteResult / DiaryEntry
```

| 层 | 载体 | 生命周期 | 谁写入 | 谁读取 |
| :--- | :--- | :--- | :--- | :--- |
| L0 | 文件 | 跨进程持久 | 爬虫 / 生成器 / 用户操作 | 加载器 |
| L1 | `ArrayList<T>` | 进程内 | `AttractionCatalog`、`UserService`、`Dataset` | 全部业务服务 |
| L2 | 自研容器 | 进程内，可重建 | 引擎的 `build` / `rebuildIndex` | 算法实现 |
| L3 | 值对象 | 单次调用 | 算法 | UI / 测试 / 报告 |

一条重要的分层纪律：**L2 不认识「景点」这个概念**。`DirectedGraph` 只知道节点与弧，`Trie` 只知道字节串，
`HashTable` 只知道键值对。业务语义全部停留在 L1，这样任何一个 L2 结构都能被单独抽出来做单元测试与基准测试，
也才能在报告里给出与业务无关的纯粹复杂度。

## 2. 数据字典

### 2.1 `data/raw/attractions.csv`

编码 UTF-8 无 BOM、换行 LF、逗号分隔、首行为表头，共 **471 条**记录：459 条维基采集 + 12 条上海补充。
按 `-popularity_score` 降序、同分按 `qid` 升序写出，因此文件顺序本身是确定的，可逐字节复现。

> **补充条目的口径**：新增的 12 条（外滩、豫园、上海博物馆、田子坊、南京路步行街、新天地、朱家角古镇、
> 上海中心大厦、思南公馆、武康路、静安寺、龙华寺）是为修正「上海只有迪士尼系」问题人工整理的公开景点，
> `qid` / `wikidata` 留空、字段覆盖按人工整理计。下表「实测填充」列的分母仍是**原始采集的 459 条**，
> 以便与采集脚本 `validate_data.py` 的口径对齐。

| # | 字段 | 类型 | 可空 | 含义 | 取值范围 / 枚举 | 来源 | 实测填充 | 示例 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | `qid` | string | 否 | Wikidata 实体编号，全局唯一主键 | `Q` + 数字 | SPARQL `?item` | 459 / 459（100%） | `Q80290` |
| 2 | `name` | string | 否 | 中文名称 | 1–65 字符 | SPARQL `?itemLabel`（zh） | 459 / 459（100%） | `故宫` |
| 3 | `name_en` | string | 是 | 英文名称 | 本项目**恒为空串** | 预留列，未采集 | **0 / 459（0%）** | 空 |
| 4 | `province` | string | 是 | 省级行政区 | 34 个不同取值 | SPARQL 祖先链 `P131+` | 380 / 459（82.8%） | `北京市` |
| 5 | `city` | string | 是 | 地级行政区 | 239 个不同取值 | SPARQL `P131` | 327 / 459（71.2%） | `北京市` |
| 6 | `longitude` | float | 否 | 经度（WGS84） | 75.989136 – 128.94 | SPARQL `P625` | 459 / 459（100%） | `116.390833` |
| 7 | `latitude` | float | 否 | 纬度（WGS84） | 18.2911 – 48.815 | SPARQL `P625` | 459 / 459（100%） | `39.915833` |
| 8 | `category` | string | 否 | 主类别（取第一个非 QID 标签） | 110 个不同取值 | SPARQL `P31` 中文标签 | 459 / 459（100%） | `博物館` |
| 9 | `tags` | string | 是 | 多类别标签，`;` 分隔，**最多 4 项** | 同 `category` 词表 | SPARQL `P31` 列表 | 443 / 459（96.5%） | `博物館;宮殿;建筑群;国家5A级旅游景区` |
| 10 | `opening_hours` | string | 是 | 开放时间原文 | 自由文本 | 中文维基信息框 | **3 / 459（0.7%）** | `每日6:00-22:00` |
| 11 | `ticket` | string | 是 | 门票信息原文 | 自由文本 | 中文维基信息框 | **0 / 459（0%）** | 空 |
| 12 | `pageviews_2025` | int | 是 | 2025 年中文维基年浏览量 | 17 – 164345 | Wikimedia Pageviews API | 341 / 459（74.3%） | `164345` |
| 13 | `sitelinks` | int | 否 | 跨语言维基条目数 | 0 – 107 | SPARQL `wikibase:sitelinks` | 459 / 459（100%） | `107` |
| 14 | `popularity_score` | float | 否 | 派生热度分，**不是用户评分** | 0.0 – 90.9 | 由 12、13 合成 | 459 / 459（100%） | `90.9` |
| 15 | `summary` | string | 是 | 中文维基首段简介 | ≤ 400 字符（加载时按 600 字节截断） | 中文维基 REST API | 338 / 459（73.6%） | `故宮，又稱紫禁城…` |
| 16 | `website` | string | 是 | 官方网站，`;` 分隔，**最多 2 个** | `http(s)://` 开头 | SPARQL `P856` | **107 / 459（23.3%）** | `https://intl.dpm.org.cn/?l=jp` |
| 17 | `wikidata` | string | 否 | 与 `qid` 恒等（冗余列，便于下游按 URL 拼接） | 同 `qid` | 同 `qid` | 459 / 459（100%） | `Q80290` |
| 18 | `wikipedia_zh` | string | 是 | 中文维基条目标题 | 自由文本 | SPARQL `?zhTitle` | **344 / 459（74.9%）** | `故宫` |

派生字段口径（与 `scripts/crawler/fetch_attractions.py` 的 `popularity_bucket` 一致）：

```text
v = log10(pageviews_2025 + 1) / 6.0        # 10^6 次/年 归一为 1.0
s = min(sitelinks, 60) / 60.0
popularity_score = round((0.7 * min(v, 1.0) + 0.3 * s) * 100, 1)
```

> **覆盖率如实说明**：`opening_hours` 3 / 459、`ticket` 0 / 459、`website` 107 / 459、
> `wikipedia_zh` 344 / 459、`province` 380 / 459、`city` 327 / 459。这些是**维基条目本身缺字段**导致，
> 抽查故宫、黄山、布达拉宫、西湖、颐和园、九寨沟、上海迪士尼的信息框，确实没有「开放时间 / 门票」参数，
> 不是解析漏抓。覆盖率偏低就留空，**不臆造、不生成式补全**——推荐与查询必须能正确处理空值，
> 这本身是需求的一部分。

三个已知的口径细节：① `name_en` 恒为空，是「预留但不采集」的列而不是采集失败，写空串是为了保证 18 列宽度恒定；
② `category` 存在简繁混用（`博物館` 与 `博物馆` 并列，共 110 个取值），检索层因此必须支持子串匹配、不能假设类别是闭集；
③ 直辖市 `province == city` 正常；普通省份若两者相同，说明没解析到地级市，此时 `city` 置空而非塞省名，避免下游按城市过滤时误命中。

### 2.2 `data/users/users.csv`

UTF-8 无 BOM、LF、逗号分隔，首行为 `#` 开头的注释行（便于人工阅读，加载器跳过 `#` 开头行与空行），
共 **12 条**用户记录。

| # | 字段 | 类型 | 可空 | 含义 | 约束 / 取值范围 | 示例 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | `uid` | int | 否 | 用户编号，注册时从 1 自增 | ≥ 1，文件内唯一 | `1` |
| 2 | `name` | string | 否 | 登录名 | 非空、≤ 32 字符、全局唯一 | `xiaoyu` |
| 3 | `password_hash` | string | 否 | 口令摘要（**不含明文**） | 恒 32 位小写十六进制 | `bd5230d35333e229f79153a2bfb57c1b` |
| 4 | `salt` | string | 否 | 每用户独立盐 | 恒 16 位小写十六进制 | `c53c06a6ff2f69d1` |
| 5 | `interest_tags` | string | 是 | 兴趣标签，以竖线分隔 | 去重；标签取自真实 `category` / `tags` 词表 | `山\|湖泊` |
| 6 | `favorites` | string | 是 | 收藏的 POI `uid`，以竖线分隔 | 整数列表，去重 | `5\|6` |
| 7 | `history` | string | 是 | 浏览历史 POI `uid`，以竖线分隔，**最近的在前** | 去重后置顶，最多 20 条（`kHistoryLimit`） | `0\|10\|5` |
| 8 | `role` | string | 是 | 用户角色（权限） | `admin` / `user`；缺省按 `user` 处理（兼容旧文件） | `admin` |

**头像不进这张表**：自定义头像存成 `data/users/avatars/u<uid>.png`（256×256 PNG，界面按圆形裁切显示），
文件名由 uid 直接推出，账号表里不记任何路径。原因有两条：① 服务器模式下启动会用服务端画像
**整体重建内存用户表**，账号表里的额外列会被抹掉；② 头像是本机资产，本来也不该跟着账号同步。
没有该文件时自动退回「首字母 + 按 uid 轮换配色」的默认头像（`makeUserAvatarPixmap`），
删号 / 「恢复默认」都会顺手删掉这个 PNG。

`role` 列是后期追加的第 8 列，旧版 7 列文件可直接载入：缺该列时全部按普通用户处理，
随后 `ensureDefaultAdmin()` 会把 uid 最小的用户提升为管理员，保证系统里始终有人能管理。
权限规则：首个注册用户自动成为管理员；最后一个管理员不允许被降级（`setRole` 返回 false），
也不允许被删除（`removeUser` 返回 false）；整表落盘仅管理员可手动触发，其余变更由
`UserSession` 自动原子写盘。

口令约束：注册与改密共用 `UserService::kMinPasswordLength = 6`；`changePassword` 需要先校验旧口令，
并在成功时换成 `deriveSalt(旧盐, 新口令)` 的新盐再重算摘要，因此同一口令先后改两次得到的
`password_hash` 不同。管理员 `resetPassword` 不校验旧口令（权限判断在 UI 层的 `UserSession`）。

口令摘要的构造路径（`src/services/user_service.cpp`，`makeSalt` 与 `hashPassword`）：

```text
salt     = hex16( fnv1a(name) XOR (uid * 0x9E3779B97F4A7C15) )
digest   = fnv1a(salt + password)
repeat 1024 times:  digest = fnv1a(hex(digest) + salt)      # FNV-1a 1024 轮迭代
password_hash = hex(digest) + hex(fnv1a(salt + hex(digest)))   # 拼接为 32 位 hex
```

课程不考核密码学，但**不存明文**是底线：CSV 里任何位置都搜不到 `demo1234`，测试用例专门断言了这一点。代价是同一口令在不同用户处摘要不同（盐不同），无法做跨用户口令统计——本场景里反而是优点。

字段内转义规则：`interest_tags` 等列表字段用 `|` 分隔，但标签本身可能含 `,` 或 `|`。写入时对
`, | \ "` 四个字符前置反斜杠，读取时按**未转义**的分隔符切分，因此 `a,b|c` 这样的标签可以无损往返。

### 2.3 站点路网 CSV 契约

程序化生成器 `Dataset::buildSite` 是默认数据源，CSV 导入是它与真实采集数据之间的接缝。两个文件都允许
`#` 开头的注释行与空行，首行表头可选（`nodes.csv` 首列写作 `id` / `ID`、`edges.csv` 首列写作 `from` 时跳过）。

**`nodes.csv`**

| # | 字段 | 类型 | 必需 | 含义 | 说明 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | `id` | int | 是 | 节点编号 | 由文件顺序决定，从 0 开始；解析后即 `NodeId` |
| 2 | `name` | string | 是 | 节点名称 | 建筑名 / 设施名 / 路口名 |
| 3 | `x` | float | 是 | 平面横坐标（米） | 站内局部坐标系，非经纬度 |
| 4 | `y` | float | 是 | 平面纵坐标（米） | 同上 |
| 5 | `kind` | int | 是 | 节点种类 | `NodeKind` 的整数序号，见下表 |
| 6 | `rating` | float | 否 | 评分 | 仅在 `kind != Intersection` 时写入 POI；缺省 4.5 |
| 7 | `heat` | float | 否 | 热度 | 同上；缺省 1000.0 |

`NodeKind` 整数映射：`0 Intersection`（路口，**不进 POI 列表**）、`1 Attraction`、`2 Teaching`、
`3 Dormitory`、`4 Office`、`5 Library`、`6 Facility`。

**`edges.csv`**

| # | 字段 | 类型 | 必需 | 含义 | 说明 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | `from` | int | 是 | 起点 `NodeId` | 必须已在 `nodes.csv` 中出现 |
| 2 | `to` | int | 是 | 终点 `NodeId` | 同上 |
| 3 | `length` | float | 是 | 道路长度（米） | 生成器取「欧氏距离 × [1.02, 1.12]」 |
| 4 | `idealSpeed` | float | 是 | 设计速度（m/s） | 主干环道 6.0、内部道路 3.4、对角小路 1.6、建筑支路 1.4 |
| 5 | `mask` | int | 是 | 通行方式位掩码 | 见下 |
| 6 | `cOffPeak` | float | 是 | 平峰拥挤度 | `(0, 1]` |
| 7 | `cPeak` | float | 否 | 高峰拥挤度 | 缺省等于 `cOffPeak` |
| 8 | `bidir` | int | 否 | 是否双向 | `0` / `1`，缺省 `1`（双向会生成两条弧） |

**`mask` 位掩码**（`enum TransportMode`，可叠加）：

| 常量 | 位值 | 十进制 | 含义 | 典型场景 |
| :--- | :--- | :--- | :--- | :--- |
| `kModeWalk` | `1 << 0` | 1 | 步行 | 所有道路，含建筑与设施支路 |
| `kModeBike` | `1 << 1` | 2 | 自行车 | 校园主干与内部道路 |
| `kModeShuttle` | `1 << 2` | 4 | 电瓶车 / 摆渡车 | 景区主干环道（路线固定、上车即走） |
| 组合 | — | 3 / 5 / 6 / 7 | 多种方式共存 | 如 `3 = 步行 + 自行车` |

一条道路可同时允许多种方式，查询时按 `mask & mode` 判定可达。单站点（`buildSite(0)`）实测：174 条道路中
步行可用 174 条（100%）、自行车 102 条、电瓶车 44 条，双向边全部展开后为 348 条有向弧。

## 3. 自研数据结构规格说明

全部位于 `include/ds/` 与 `include/core/`，**不使用** `std::sort`、`std::priority_queue`、
`std::unordered_map`、`std::map`、`std::set`、`std::string::find` 顶替。

### 3.1 `ArrayList<T>`（`include/ds/array_list.h`，133 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | 连续堆内存 `T* data_` + `int size_` + `int cap_`，元素按下标紧密排列，无哨兵 |
| 关键不变量 | `0 <= size_ <= cap_`；`cap_ == 0` 时 `data_ == nullptr`；`swap` 后两者内容互换、源不变为悬垂 |
| 时间复杂度 | 随机访问 `O(1)`；尾部追加均摊 `O(1)`、最坏 `O(n)`（扩容）；`popBack` `O(1)`；`reserve` 拷贝 `O(n)`；插入/删除中间元素 `O(n)` |
| 空间复杂度 | `O(cap_)`，容量按 2 倍增长（首次 8），最坏浪费 `O(n)` |
| 边界条件 | 越界 `operator[]` 不检查（与 STL 一致，调试期靠测试覆盖）；`popBack` 空表返回而不崩溃；移动构造后源被置空，二次移动安全；Rule of Five 完整实现 |

### 3.2 `MinIndexHeap`（`include/ds/binary_heap.h`，112 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | 三数组并行：`heap_`（槽位 → 节点 id）、`key_`（节点 id → 当前距离）、`pos_`（节点 id → 槽位，`-1` 表示不在堆内） |
| 关键不变量 | `heap_[pos_[id]] == id` 双向一致；`pos_[id] == -1 ⟺ id` 不在堆；父键 ≤ 子键（最小堆）；`size_ <= capacity` |
| 时间复杂度 | `insertOrDecrease` `O(log n)`；`decreaseKey` `O(log n)`；`minId` / `minKey` `O(1)`；`popMin` `O(log n)`；`contains` / `keyOf` `O(1)`；`reset(n)` `O(n)` |
| 空间复杂度 | `O(n)`（3n 个槽），无额外分配 |
| 边界条件 | 对已在堆内的 id 调用 `insertOrDecrease` 且新键更大时**不动**（只减不增）；对不在堆的 id 调用 `decreaseKey` 返回 `false`；空堆 `popMin` 返回 `kInvalidNode`；`reset` 后所有 `pos_` 归 -1 |

### 3.3 `BinaryHeap<T, Compare>`（`include/ds/min_heap.h`，166 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | `std::vector<T> data_`（仅此处允许用标准容器承载元素，堆序完全自维护）+ 比较器 `comp_` |
| 关键不变量 | 对任意 `i > 0` 有 `comp_(data_[(i-1)/2], data_[i]) == false`（父不劣于子） |
| 时间复杂度 | `push` / `pop` `O(log n)`；`top` `O(1)`；`replaceTop` `O(log n)`；建堆 `O(n)`；`selectTopK` `O(N log K)`；`quickSort` 平均 `O(N log N)`、最坏 `O(N²)`（三数取中降低触发概率） |
| 空间复杂度 | `O(n)`；`selectTopK` 额外 `O(K)` |
| 边界条件 | 空堆 `top` / `pop` 抛 `std::out_of_range("BinaryHeap::top on empty heap")`；`k >= n` 时 `selectTopK` 等价于全排序；比较器相等时保持稳定顺序由调用方保证（`IndexedTopK` 用 id 兜底） |

### 3.4 `DirectedGraph`（`include/ds/directed_graph.h`，180 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | **弧 / 边分离**的链式邻接表。`edges_` 存逻辑道路（`u, v, length, idealSpeed, mask, cOffPeak, cPeak, bidirectional`）；`head_[u]` 指向节点 `u` 的首次出弧；`next_[a]` 指向同起点的下一条出弧；弧侧并行六数组 `arcTo_ / arcFrom_ / arcLen_ / arcEdge_ / arcMask_ / arcSpeed_`；节点侧 `nodes_` 存 `name, x, y, kind, poiTag` |
| 关键不变量 | 每条双向道路恰好生成 2 条弧、共享同一 `edgeId`；`arcEdge_[a]` 必为合法道路下标；`arcLen_[a] == edges_[arcEdge_[a]].length`；链式遍历以 `-1` 结尾；`arcCount() == 2 × 双向道路数 + 单向道路数` |
| 时间复杂度 | `addNode` / `addEdge` 均摊 `O(1)`；遍历某点出弧 `O(outdeg)`；全图遍历 `O(V + E)`；`congestion` / `effectiveSpeed` `O(1)`；`euclidean` `O(1)` |
| 空间复杂度 | `O(V + E)`，常数项约为 `sizeof(NodeInfo) + 9 × sizeof(int/double)` 每弧 |
| 边界条件 | 非法 `NodeId` 的弧访问不检查（由上层保证）；`peakWeight` 对负时间做 clamp；`congestion` 下限 0.02 防除零；`maxPossibleSpeed` 取三种方式最大值，保证 A\* 启发式可采纳 |
| 附：拥挤度模型 | `c(e,t) = c_off + (c_peak - c_off) · w(t)`，`w(t) = max(exp(-0.5·((h-8)/1.1)²), exp(-0.5·((h-18)/1.4)²))`，`h = (t/3600) mod 24`，`w` 截断到 `[0,1]`；实际速度 `v = min(idealSpeed, 该方式速度上限) × c` |

单站点实测规模：`nodes = 121`、`edgeCount = 174`、`arcCount = 348`、`pois = 72`（20 建筑 + 52 设施）。

### 3.5 `HashTable<K, V>`（`include/ds/hash_table.h`，266 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | 桶数组 `Node** buckets_` + `capacity_` + `size_`，冲突用**链地址法**，每个 `Node{K key; V value; Node* next;}` 单独 `new` |
| 关键不变量 | `size_ <= capacity_ * 0.75`（插入前先判断，超限即 `rehash(capacity_ * 2)`）；每个桶内链表长度期望 `O(1)`；`capacity_` 恒为 2 的幂且 ≥ 8 |
| 哈希函数 | 整数键用 murmur 风格 finalizer（`x^=x>>33; x*=0xff51afd7ed558ccd; ...`）打散低位；字符串键用 **FNV-1a 64**（basis `14695981039346656037`、prime `1099511628211`） |
| 时间复杂度 | 查找 / 插入 / 删除平均 `O(1)`，最坏 `O(n)`（全部同桶）；`rehash` `O(n)`；`forEach` `O(capacity + size)` |
| 空间复杂度 | `O(capacity + n)`，负载因子上限 0.75 意味着桶数组最多浪费 25% 槽 |
| 边界条件 | `getOrCreate` 对缺失键插入默认值；`erase` 对不存在的键返回 `false`；`find` 返回指针，**rehash 后失效**（文档与测试均按「不跨 rehash 持有」约束使用）；拷贝构造深拷贝整条链，移动后源置空；`clear` 保留桶数组 |

### 3.6 `Trie`（`include/ds/trie.h`，175 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | 全部平铺在三个数组里，**节点与边分开**：`Node{int firstEdge; int value; int subtreeCount;}`（12 字节）、`Edge{unsigned char byte; int child; int next;}`（9 字节）、`values_` 存叶子对应的外部编号。`firstEdge` 是该节点首条出边下标，出边之间用 `next` 串成兄弟链 |
| 关键不变量 | 每条边恰属于一个父节点，且 `byte` 在兄弟链中唯一；`subtreeCount` 等于该子树下 `value >= 0` 的叶子数；`value == -1` 表示「到此为止不是完整键」；`nodeCount == edgeCount + 1`（树形结构） |
| 时间复杂度 | 插入 / 查找 / `countPrefix` `O(L · B)`，`L` 为键字节长、`B` 为兄弟链平均长度（实测 < 8）；`collectPrefix` `O(L + K)`；`size` / `nodeCount` / `edgeCount` `O(1)` |
| 空间复杂度 | `O(节点数 × 12 + 边数 × 9)` 字节，实测 **5 万键 → 50013 节点 / 50012 边**，约 1.05 MB |
| 边界条件 | 空键 `insert("")` 写入根节点；重复键覆盖原 `value` 而不是新增叶子；`countPrefix` 无匹配返回 0；字节级切分对 UTF-8 中文天然安全（不会切坏码点，因为只做前缀比较） |

> 实测：5 万键规模下节点 50013、边 50012（`nodeCount == edgeCount + 1` 成立）；前缀「景点」命中 50000 条
> 耗时 0.013 μs，「景点名称1」命中 11111 条耗时 0.044 μs。小样例（44 节点 / 43 边）用于单元测试。

### 3.7 `PostingList` 与 `InvertedIndex`（`include/core/poi_query.h`）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | `PostingList` 内部 `ArrayList<int> ids_`，**升序**存放候选下标；`InvertedIndex` 内部 `HashTable<std::string, PostingList>`，token → 倒排链 |
| 关键不变量 | 每条倒排链升序且去重（`addUnordered` 后必须 `sort` 才能 `contains` 二分）；`intersect` 以**最短链**为驱动，其余链用双指针归并 |
| 时间复杂度 | `add` `O(1)` 摊还；`sort` `O(m log m)`；`contains` 二分 `O(log m)`；`intersect(k 条链，最短长 m)` `O(k · m · 平均推进)`，远优于对全集做 `O(N)` 过滤 |
| 空间复杂度 | `O(Σ 倒排项数)`，即 token 出现总次数的整数数组开销 |
| 边界条件 | 空倒排链参与求交直接得空集；任一 token 不在词表 → 交集为空（AND 语义）；单 token 查询退化为直接返回该链；`removeDocument` 需同步清理空链，否则 `tokenCount` 虚高 |

实测：471 条真实景点建成 **3018 个 token / 20677 条倒排项**；索引路径 `scanned = 0`，线性对照组 `scanned = N`。

### 3.8 `IndexedTopK`（`include/ds/topk.h`，338 行）

| 维度 | 内容 |
| :--- | :--- |
| 存储布局 | 元素 `Entry{int id; double score;}` 组成**最大堆**（堆顶是最差元素，便于 O(1) 判断是否淘汰），外加 `HashTable<int,int> pos_` 记录 id → 堆下标 |
| 关键不变量 | `pos_[heap_[i].id] == i` 双向一致；堆序满足父节点分数 ≥ 子节点（最大堆）；`upsert` 后按分数变化方向上浮或下沉，**每步同步更新 `pos_`** |
| 时间复杂度 | `upsert` `O(log N)`（定位 `O(1)` + 上浮/下沉 `O(log N)`）；`erase` `O(log N)`；`topK(k)` `O(k log N)`；`scoreOf` / `contains` `O(1)`；建堆 `O(N)` |
| 空间复杂度 | `O(N)`（N 为纳入索引的候选数），另加哈希表约 `O(N)` 槽位 |
| 边界条件 | 同分按 id 升序排列，保证结果**可复现**（不受堆内部布局影响）；对不存在的 id `erase` 返回 `false`；`k > size` 收敛为全部；空索引 `topK` 返回空列表 |

推荐引擎的完整路径因此是：`recommend` 走「大小为 K 的最小堆」`O(N log K)`，`recommendFromIndex` 走
「索引最大堆」`O(k log N)`，二者结果必须一致——`crossCheckTopK` 就是为此写的回归探针。

## 4. 内存实体关系

### 4.1 字段表

**`PoiCandidate`**（`include/common/poi_types.h`，推荐 / 检索 / 周边查询的唯一候选对象）

| 字段 | 类型 | 默认 | 含义 |
| :--- | :--- | :--- | :--- |
| `uid` | int | -1 | 进程内唯一编号，推荐/索引/去重的键 |
| `siteIndex` | int | -1 | 所属站点（`Dataset` 索引）；全局景点目录为 -1 |
| `qid` | string | 空 | 外部主键（Wikidata QID），无则空 |
| `nodeId` | `NodeId` | `kInvalidNode` | 对应路网节点，无路网数据时为 -1 |
| `name` / `nameEn` | string | 空 | 名称 |
| `category` / `region` | string | 空 | 类别 / 省·市·校区 |
| `summary` / `hours` / `ticket` | string | 空 | 简介 / 开放时间 / 门票，均可空 |
| `tags` | string | 空 | `;` 分隔标签串 |
| `kind` | `NodeKind` | `Attraction` | 节点种类 |
| `rating` | double | 4.5 | 评分 0–5 |
| `heat` | double | 1000.0 | 热度（浏览量或内部热度分） |
| `longitude` / `latitude` | double | 0.0 | 经纬度 |

**`RecommendItem`**：`uid`、`nodeId`、`name`、`category`、`region`、`score`、`rating`、`heat`、`rank`（1 起）。
**`NearbyItem`**：`uid`、`nodeId`、`name`、`category`、`roadDistance`（真实路网距离/米）、
`straightDistance`（直线距离，仅对比实验，**不参与排序**）、`rating`、`rank`。
**`PoiInfo`**（`include/storage/dataset.h`，站点内 POI）：`nodeId`、`name`、`category`、`kind`、
`rating`（默认 4.5）、`heat`（默认 1000.0）。
**`UserRecord`**：`uid`、`name`、`passwordHash`、`salt`、`interestTags`（`ArrayList<string>`）、
`favorites`（`ArrayList<int>`）、`history`（`ArrayList<int>`，最近在前）。

### 4.2 关系图

```text
  attractions.csv (471 x 18)              users.csv (12 x 8)      avatars/u1.png
        |  AttractionCatalog::load              |  UserStore::loadUsers
        v                                       v
  PoiCandidate                            UserRecord
   uid  主键，全系统的外键目标              uid  主键
   qid  外部唯一                           name 唯一
   nodeId --> DirectedGraph 的节点下标      interestTags / favorites / history
   rating / heat / tags                          |
        |                                        +-- 引用 PoiCandidate.uid
        +--> PoiQueryEngine  nameTrie / tagTrie / inverted_
        +--> RecommendEngine uidToIndex_ / IndexedTopK
        +--> NearbyService   需要 nodeId 才能算路网距离

  Dataset::buildSite(index)   固定种子 index * 2654435761 + 12345
        v
  DirectedGraph  121 节点 / 174 道路 / 348 弧  --->  PoiInfo (72)，nodeId 指回图节点
```

四条外键关系，全部靠**整数下标**而非指针，因此可以整体拷贝、可以序列化、也不会出现悬垂引用：

1. `UserRecord.favorites / history` → `PoiCandidate.uid`（`users.csv` 里存的就是整数 uid，不是 QID）。
2. `PoiCandidate.nodeId` → `DirectedGraph` 的节点下标，`kInvalidNode` 表示该候选没有路网位置（如全局景点目录里的条目）。
3. `PoiInfo.nodeId` → `DirectedGraph` 节点，由 `buildSite` 或 `loadNodesCsv` 建立。
4. `RecommendItem / NearbyItem.uid` → `PoiCandidate.uid`，只是值拷贝的结果视图，不回写。

## 5. 数据规模核对表

| 指标 | 课程底线 | 实际值 | 校验方式 |
| :--- | :--- | :--- | :--- |
| 景区 / 校园总数 | ≥ 200 | **220**（100 景区 + 120 校园） | `Dataset::siteCount()`；`test_core [3]` 对全部 220 个站点逐个 `buildSite`，要求每站 `arcCount() >= 200` 且 `pois >= 70` |
| 真实景点条目 | 无硬性要求 | **471**（459 采集 + 12 补充，上海 27） | `validate_data.py` 行数校验（≥ 200）；`test_member_b` 载入计数 |
| 省级行政区覆盖 | 无硬性要求 | **34** | `validate_data.py` 去重统计 |
| 单站点建筑物 | ≥ 20 | **20** | `test_core [3]` 按 `kind != Facility` 计数 |
| 服务设施种类 | ≥ 10 种 | **10** | `test_core [3]` 用 10 位类别位图，要求全 10 位被置 |
| 服务设施数量 | ≥ 50 | **52** | `test_core [3]` 计数 |
| 单站点节点数 | 无硬性要求 | **121** | 生成器输出；`test_core [3]` 断言 `>= 100` |
| 内部道路有向边 | ≥ 200 | **348 条弧**（174 条道路） | `test_core [3]` 断言 `arcCount() >= 200` |
| 系统用户数 | ≥ 10 | **12** | `validate_data.py` 计数；`test_member_b` 全部登录成功 |
| Trie 索引规模 | 无硬性要求 | 5 万键 → **50013 节点 / 50012 边** | `test_member_b` 基准输出 |
| 倒排索引规模 | 无硬性要求 | 471 景点 → **3018 token / 20677 倒排项** | `test_member_b` 打印 `tokenCount` / `postingCount` |

自动化校验分两道：

- **数据侧** `scripts/crawler/validate_data.py`：UTF-8 无 BOM、无 CRLF、行数 ≥ 200、关键字段非空、
  `qid` 与坐标去重、坐标落在中国外接框 `(73.0, 3.0, 136.0, 54.0)` 内、数值字段可解析、
  无 wikitext / HTML 残留，并打印每个字段的填充率。
- **代码侧** `test_member_b`：3255 项断言，覆盖目录载入、Trie / 倒排 / 周边 / 推荐 / 用户读写全路径，
  以及 `ts_tests` 的 90 项跨模块断言（含 `[3] Dataset / Graph scale` 对上述硬指标的逐条校验）。

## 6. 数据的可复现性

### 6.1 爬虫三阶段

`scripts/crawler/fetch_attractions.py` 的子命令为 `fetch | build | all`，三个阶段各自落盘，互不覆盖：

| 阶段 | 函数 | 输入 | 输出 | 说明 |
| :--- | :--- | :--- | :--- | :--- |
| ① 拉取 | `stage_fetch_sparql` | Wikidata SPARQL 端点 | `attractions_sparql.json`（479 条） | 以 `P31/P279* = Q570116`（旅游景区）为根，限定 `P17 = Q148`（中国），聚合类别、行政区祖先链、官网、跨语言条目数 |
| ② 富化 | `stage_enrich` | 中文维基 REST API | `attractions_enrich.json` | 逐条补首段简介、信息框开放时间与门票、中文条目标题；每 25 条回写一次，支持断点续跑 |
| ③ 构建 | `build_csv` + `write_meta` | 前两阶段 JSON | `attractions.csv`（459 行，后续人工补 12 行上海景点 → 471 行）+ `attractions.meta.json` | 应用四条剔除规则、清理 `city == province`、按 `-popularity_score` 与 `qid` 排序、以 LF 写出 |

剔除规则全部记录在 `meta.json` 的 `rejected` 与 `reject_rules` 中，**不静默删数据**：
`no_coord`（无坐标）、`outside_china_bbox`（出框，多为境外同名游乐设施）、`no_label`（无标签或退化为 QID）、
`ride_without_region`（无类别且无行政区，通常是园区内单个游乐设施）。本次实际剔除 20 条
（`no_label` 8 条、`outside_china_bbox` 12 条），479 − 20 = 459；此后又人工补充 12 条上海景点，最终 471 行。

### 6.2 离线重建一致性

第 ③ 阶段**只依赖前两阶段 JSON**，不访问网络。因此把 `attractions_sparql.json` 与
`attractions_enrich.json` 留在仓库里，就能离线重建 CSV：

```bash
python scripts/crawler/fetch_attractions.py build
```

实测结果：离线重建出的 `attractions.csv` 与仓库中的文件**逐字节一致**，两者 MD5 均为
`6a5e006a892c502541a8523f94281d01`。一致性由三件事保证：固定排序键（`-popularity_score`, `qid`）、
固定换行符（`lineterminator="\n"`）、固定浮点格式（`%.6f`）与固定的 `round(..., 1)`。

### 6.3 用户数据重建

`tools/seed_users.cpp` 编译为 `build/bin/seed_users.exe`，内置 12 个种子账号（用户名、兴趣标签、
收藏与历史 QID），口令统一为 `demo1234`。默认写入 `data/users/users.csv`，`--print` 只打印不落盘：

```bash
./build/bin/seed_users.exe --print      # 校验用，输出应逐行等于 users.csv 的数据行
./build/bin/seed_users.exe              # 重建 data/users/users.csv
```

实测 `--print` 输出与仓库文件前两行完全一致（`1,xiaoyu,bd5230d35333e229f79153a2bfb57c1b,c53c06a6ff2f69d1,山|湖泊,5|6,0|10|5`）。
因为摘要算法确定（FNV-1a 1024 轮）且盐由 `name` 与 `uid` 确定性派生，同一份种子数据每次重建都得到**完全相同**的
`password_hash` 与 `salt`，不依赖随机数，也不依赖系统时间。

### 6.4 站点路网重建

`Dataset::buildSite(index, ...)` 使用固定线性同余生成器，种子为 `index * 2654435761 + 12345`，
因此第 `i` 号站点每次生成的路网（节点坐标、道路长度、拥挤度参数、POI 名称）完全一致。这也是
`test_core [3]` 能对「121 节点 / 348 弧 / 52 设施」做精确断言的前提——如果生成器带随机种子，
测试就只能写成范围断言，规模核对表也就失去意义。

## 7. 与其他文档的交叉引用

- [01 · 需求分析与用例图](01_requirements.md)：本文第 5 节的规模指标对应那里的课程硬指标表。
- [02 · 总体方案设计](02_architecture.md)：分层架构与模块接口契约。
- [04 · 路网导航模块详细设计与算法对比实验](04_routing_detail.md)：`DirectedGraph` 与拥挤度模型的完整推导。
- [06 · 成员 C 模块详细设计、实测性能对比与用户使用说明](06_member_c_design_and_test.md)：`DiaryEntry`、跳表与压缩格式。
- [07 · 推荐、查询与周边设施模块详细设计与算法对比实验](07_recommend_query_detail.md)：本文第 3.5–3.8 节各结构的实测对比。
- [数据说明](../data/README.md)：数据来源、许可与缺口的原始记录。
