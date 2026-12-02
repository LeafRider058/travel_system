# 数据目录说明

本目录存放项目的**初始测试数据集**。当前已落地的是景点基础数据（成员 B 负责），路网、用户、日记等数据由其他成员按 `docs/AI_COLLABORATION_PLAN.md` 的约定补充。

## 目录结构

```text
data/
└── raw/                          # 原始抓取产物，只增不改，可离线复现
    ├── attractions_sparql.json   # 阶段一：Wikidata 原始查询结果（含完整 SPARQL 语句）
    ├── attractions_enrich.json   # 阶段二：维基百科补充（热度、简介、开放信息）
    ├── attractions.csv           # 阶段三：清洗后的最终表，供程序直接导入
    └── attractions.meta.json     # 元数据：数据源、条数、字段填充率、已知缺口
```

三阶段文件全部保留，是为了让「csv 能被 json 离线重建」——答辩或 Code Review 时不必重新联网，运行 `build` 即可复现同一份 csv。

## 当前数据规模

| 指标 | 数值 |
| --- | --- |
| Wikidata 原始返回 | 496 行（479 个唯一实体） |
| 剔除条目 | 20（`no_label` 8 条无中文标签、`outside_china_bbox` 12 条坐标落在中国境外框外） |
| 最终入库 | **459 行 × 18 列** |
| 覆盖省级行政区 | 34 个（含直辖市与港澳台） |
| 课程要求下限 | 景区 ≥200 个 |

12 条境外坐标多为迪士尼/环球影城等游乐设施在 Wikidata 上绑定了境外总部的点位（如阿纳海姆、巴黎、东京），已按中国外接框 `(73.0, 3.0, 136.5, 53.6)` 剔除并记录在 `attractions.meta.json` 的 `rejected` 中，不做坐标改写。

自检命令 `python scripts/crawler/validate_data.py` 会校验：UTF-8 无 BOM、无 CRLF、行数 ≥200、关键字段非空、`qid`/坐标去重、坐标落在中国外接框内、数值字段可解析、文本无 wikitext 与 HTML 残留。当前 **459 行全部通过**。

## 数据来源与许可

| 用途 | 来源 | 接口 | 许可 |
| --- | --- | --- | --- |
| 景点清单、坐标、类别、所属行政区、官网 | Wikidata | `https://query.wikidata.org/sparql` | CC0 1.0（公有领域） |
| 热度指标（年度浏览量） | Wikimedia Pageviews API | REST `metrics/pageviews/per-article` | CC0 1.0 |
| 简介文本、开放时间、门票 | 中文维基百科 | REST `core/v1/wikipedia/zh/page/{title}` | CC BY-SA 4.0（需署名，见下） |

选用开放数据而非爬取商业站点（携程/马蜂窝/高德），原因有三：无需鉴权、无 robots/条款风险、可被第三方独立复现验证。中文维基内容按 CC BY-SA 4.0 使用，转载衍生内容需同样以 CC BY-SA 4.0 发布并注明来源。

## 字段说明（`attractions.csv`）

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `qid` | string | Wikidata 实体 ID（如 `Q9181`），全表唯一，作为主键 |
| `name` | string | 景点中文名（Wikidata 中文标签） |
| `name_en` | string | 英文名，预留字段，当前为空 |
| `province` | string | 省级行政区，取自 `P131+` 完整祖先链（含直辖市与港澳台特例） |
| `city` | string | 地级行政区（优先取以「市/自治州/地区/盟」结尾的上级行政区）；非直辖市若解析结果与省同名则以空值代替，避免下游按城市过滤出错 |
| `longitude` | float | 经度，WGS-84，6 位小数 |
| `latitude` | float | 纬度，WGS-84，6 位小数 |
| `category` | string | 主类别（Wikidata `P31` 中文标签，如「国家5A级旅游景区」；中文标签缺失时退回英文标签） |
| `tags` | string | 次要类别，`;` 分隔，最多 4 个 |
| `opening_hours` | string | 开放时间，取自维基信息框；无则留空 |
| `ticket` | string | 门票信息，取自维基信息框；无则留空 |
| `pageviews_2025` | int | 2025 年中文维基月均浏览量累计，缺失为空 |
| `sitelinks` | int | 跨语言维基条目数，反映国际知名度 |
| `popularity_score` | float | 0–100 派生热度分 = 0.7×log 归一浏览量 + 0.3×sitelinks 归一 |
| `summary` | string | 中文维基首段纯文本，≤400 字；缺失为空 |
| `website` | string | 官网，`;` 分隔，最多 2 个 |
| `wikidata` | string | 同 `qid`，便于与外部数据关联 |
| `wikipedia_zh` | string | 中文维基条目名，可用于拼接条目链接 |

### 关于「热度」的说明

课程要求推荐算法需要热度/评分输入。开放数据中**不存在可信的用户评分**，因此本数据集：

- **不设** `rating`（评分）字段，也不臆造数值；
- 用 `pageviews_2025` + `sitelinks` 合成 `popularity_score` 作为客观热度代理指标；
- 若后续需要真实评分，应由成员 B 在报告中说明获取渠道与合规性，或在推荐模块中改用「日记点赞/收藏」等站内行为数据。

## 复现方式

```bash
# 全量重抓（联网，约 15-20 分钟，受维基媒体限流影响）
python scripts/crawler/fetch_attractions.py fetch

# 仅由已抓取的 json 重建 csv（离线、秒级、结果确定）
python scripts/crawler/fetch_attractions.py build

# 数据自检（条数、字段完整性、去重、编码、坐标合法性）
python scripts/crawler/validate_data.py
```

`fetch` 支持断点续跑：`attractions_enrich.json` 每 25 条回写一次，中断后重跑只处理未完成的条目。调试时可用 `--limit N` 只处理前 N 条。

修改了正文/信息框的解析规则后，旧 `attractions_enrich.json` 里存的仍是用旧规则抽出来的简介与开放时间，需要加 `--refresh-enrich` 强制全量重抓，否则 `build` 只会沿用旧文本：

```bash
python scripts/crawler/fetch_attractions.py all --refresh-enrich
```

## 数据缺口（已知且未编造）

1. **评分缺失**：见上节，改用浏览量派生热度。
2. **开放时间/门票覆盖率极低**：本轮全量抓取中 `opening_hours` 仅 3/459（0.7%），`ticket` 为 0/459。抽查故宫、黄山、布达拉宫、西湖、颐和园、九寨沟、上海迪士尼等条目，其信息框根本没有「开放时间」「门票」参数——不是解析漏抓，是中文维基百科本身普遍不写这两项。若课程演示需要，应由成员 B 在报告中说明来源限制，或改由人工补充少量重点景区，**不得批量臆造**。相应地，`looks_like_opening_hours()` 会拒收「1995年5月1日」「1908年」「7月5日」这类建园日期，防止把开园时间当成营业时间。
3. **英文名缺失**：中文维基标签无英文对应，`name_en` 暂留空，可由后续 `sitelinks` 关联的英文维基条目补齐。
4. **类别粒度不均**：5A/4A 景区覆盖较好，小型公园、博物馆等依赖 Wikidata 标注完整度。
5. **坐标精度**：Wikidata `P625` 多为点位中心，非景区边界；路网连通需成员 A 的园区内部节点数据配合。
