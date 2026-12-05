# 11 地图矢量瓦片重构方案

> 目标：把现有「位图瓦片 + 矢量叠加层」的地图渲染流程，改造为「矢量瓦片统一渲染」，
> 使地图在任意缩放级别下道路、边界与标注均按矢量重新绘制，放大不出现像素化模糊。
>
> 本文档按「现状与问题 → 方案设计 → 改造清单 → 验证方法」组织，可直接作为实施依据。
> 文中标注（待补充：…）的条目为现有代码与数据中无法确认的信息，实施前需确认，不做臆测。

---

## 一、现状与问题

### 1.1 现有渲染链路

现有地图由两条独立的渲染路径叠在一起，二者都挂在同一个 `QGraphicsScene` 上：

```
MapView (QGraphicsView + QGraphicsScene)
├── 位图层：QGraphicsPixmapItem × 12        zValue = -10 / -9
│     └── 高德栅格瓦片 PNG，256×256 像素，setScale(metersPerPx_)
└── 矢量层：QGraphicsLineItem / QGraphicsEllipseItem / QGraphicsSimpleTextItem
      ├── 道路      drawRoads()          zValue = -2 / 0
      ├── 节点      drawNodes()          zValue = 1 / 2 / 3 / 3.5
      ├── 重点地标  drawFocusLandmark()  zValue ≈ 5
      ├── 起终点    drawSelection()      zValue = 6.8 / 7 / 7.2
      └── 路径带    drawRouteRibbon()    zValue = 4.5
```

关键代码位置：

| 环节 | 位置 | 说明 |
| --- | --- | --- |
| 视图初始化 | `src/ui/map_view.cpp:62-78` | `QGraphicsView`，开启 `Antialiasing` / `TextAntialiasing` / `SmoothPixmapTransform`，`AnchorUnderMouse`，`SmartViewportUpdate` |
| 瓦片划分常量 | `src/ui/map_view.cpp:44-45` | `kGridX = 4`、`kGridY = 3`，即一次只铺 **4×3 = 12 张 256×256 瓦片**（1024×768 像素） |
| 缩放级别选取 | `src/ui/map_view.cpp:165-182` | `int zoom = 16;` 或取自 `siteGeoFor()` 的 `raw.zoom` 或 `customGeoZoom_`（默认 16） |
| 每像素米数 | `src/ui/map_view.cpp:180` | `metersPerPx_ = 156543.03392 * cos(lat) / 2^zoom`（Web Mercator） |
| 场景尺寸 | `src/ui/map_view.cpp:182-184` | `worldW = kGridX * 256 * metersPerPx_`，即整个场景只对应 12 张瓦片的范围 |
| 瓦片铺排 | `src/ui/map_view.cpp:271-333` | 双层 for 循环逐张创建 `QGraphicsPixmapItem`，`setPos(gx*cellW, gy*cellH)` + **`setScale(metersPerPx_)`** |
| 瓦片下载与缓存 | `src/ui/map_view.cpp:334-407` | 磁盘缓存 `cache/tiles/{layerKey}_{z}_{x}_{y}.png`；未命中则 `QNetworkAccessManager::get` |
| 瓦片加载入口 | `src/ui/map_view.cpp:202`（`rebuild()` 内唯一调用） | **只在 `rebuild()` 时取一次瓦片** |
| 道路绘制 | `src/ui/map_view.cpp:420-450` | `QGraphicsLineItem`，`pen.setWidthF((mainRoad ? 2.5 : 1.5) * s)` |
| 节点绘制 | `src/ui/map_view.cpp:452-512` | 圆点 + 胶囊底 + `QGraphicsSimpleTextItem` 标注 |
| 线宽/字号系数 | `src/ui/map_view.cpp:423 / 454 / 525 / 578 / 628` | `s = max(0.75, metersPerPx_ * 0.85~0.95)`，**随 `metersPerPx_` 线性放大** |
| 视图缩放 | `src/ui/map_view.cpp:729-736`、`749-755` | `zoomIn/zoomOut/wheelEvent` 只调用 `scale(1.18~1.22)` |

### 1.2 瓦片如何划分

- **空间划分**：标准 Web Mercator 四叉金字塔，`latLonToFracTileXY()`（`src/ui/map_tiles.cpp:58-64`）把 GCJ-02 经纬度换算成分数瓦片坐标，整数部分即瓦片号 `(x, y, z)`。
- **单次视口划分**：以目标点所在瓦片为中心，向左上偏移 `kGridX/2`、`kGridY/2`，得到 `startX/startY`（`src/ui/map_view.cpp:189-190`），然后铺 4×3 共 12 张。
- **瓦片像素尺寸**：**256×256 像素**（`256.0` 硬编码于 `src/ui/map_view.cpp:182-183`、`246-247`、`253`、`281`）。
- **层级 `z`**：全场景**只使用一个固定层级**——`siteGeoFor()` 按站点返回 13~17 中的某一个（`src/ui/map_tiles.cpp:99-178`，30 个景区 + 30 个校园坐标表，`siteCount()` = 220 时按 `local % 30` 复用并做小幅经纬偏移）。

### 1.3 每级缩放的绘制流程

现有实现中，**「缩放级别」与「视图缩放」是两件互不相关的事**：

1. **选站点 / 切图层** → `setService()` / `setLayerMode()` → `rebuild()`
   - 重算 `zoom`、`metersPerPx_`、`mapBounds_`；
   - `loadRealMapTiles()` 按这**唯一一个 z** 下载 12 张瓦片；
   - `drawRoads()` / `drawNodes()` 等一次性建好所有矢量图元；
   - `fitAll()` 把整幅 12 瓦片场景塞进视口。
2. **用户滚轮 / `zoomIn()` / `zoomOut()`** → 只调用 `QGraphicsView::scale(factor)`
   - **不重新算 `zoom`，不重新取瓦片，不重画矢量**；
   - 视图变换矩阵直接把 12 张 256×256 的位图放大到任意倍数。

`redrawGraphOverlay()`（`src/ui/map_view.cpp:144-151`）只重建矢量图元，同样不碰瓦片。

### 1.4 放大后模糊的具体原因

按像素链路逐项拆解：

1. **位图源只有 256×256 像素**。以 `z=16` 为例，`metersPerPx_ ≈ 2.0 m/px`（纬度 30° 附近），一张瓦片覆盖约 512 m × 512 m。
2. **`setScale(metersPerPx_)` 把 1 像素放大成 `metersPerPx_` 个场景单位**（`src/ui/map_view.cpp:281/295/309`）。场景单位与米 1:1，因此一张瓦片在场景里占 `256 × 2.0 = 512` 单位宽。
3. **`fitAll()` 之后视图再套一层变换**。12 张瓦片场景宽 `4 × 512 = 2048` 单位，视口宽约 1000 px → 初始视图变换约 `0.49×`，位图被**缩小**，此时看起来还清晰。
4. **用户放大时**，视图变换 `scale()` 从 `0.49` 一路涨到 `2×/4×/8×`（每次 1.18~1.22 倍，20 次滚轮即 30 倍）。位图被插值放大，**每 1 个源像素被拉成 2~30 个屏幕像素**。
5. `setRenderHint(QPainter::SmoothPixmapTransform)`（`src/ui/map_view.cpp:68`）在海量放大时只做双线性插值，结果是**边缘发虚、文字糊成一团马赛克**，并不会补充任何细节。
6. **永远不会加载更高级瓦片**：`loadRealMapTiles()` 全仓库只有 `rebuild()` 一个调用点（已用 `grep -n "loadRealMapTiles" src/ui/map_view.cpp` 核实，仅 `:202` 与定义 `:227`），所以放大后想看清的地方**永远停留在点选站点时那一个 `z` 的像素量**。

此外还有两个「非模糊但同样属于放大失真」的问题，改造时需一并处理：

- **矢量线宽与字号随缩放线性膨胀**：`s = max(0.75, metersPerPx_ * 0.85)`（`src/ui/map_view.cpp:423`）是**场景单位**，视图放大 N 倍后屏幕线宽也放大 N 倍 → 放大到 4 倍时主干道变成约 10 px 的粗杠、标注文字大到遮住半个屏幕。矢量本身不糊，但**没有 LOD 管理**。
- **标注无避让**：`drawNodes()` 逐节点无条件画标签（`src/ui/map_view.cpp:495-512`），只对重点地标做了 58×s 半径的避让，放大后标签互相叠压。

### 1.5 一句话指出关键问题点

> **地图只按「选站点时的唯一一个缩放层级」下载过一遍 256 px 的栅格瓦片，之后所有的放大都只是在 `QGraphicsView` 里用双线性插值拉伸同一批位图，既没有更高层级的瓦片，也没有矢量重绘，所以必然像素化。**

---

## 二、方案设计

### 2.1 总体思路

把「底图位图 + 矢量叠加」的**双轨结构**，改成**单一矢量管线**：

```
数据源（路网拓扑 / 建筑 / 设施 / 边界）
   └── 切片器（构建期或运行时）  →  .tsvt 矢量瓦片（几何 + 属性）
          └── 瓦片仓库（内存 LRU + 磁盘 cache/tiles_v）
                 └── 视图层：按当前 zoom 取瓦片 → 反序列化 → QPainter 路径绘制
                        ├── 线宽/字号由「屏幕像素」定义，与缩放解耦（LOD 样式表）
                        └── 标注碰撞检测 → 分级显示
```

要点：**几何以矢量形式存、以矢量形式画**，屏幕上的每个像素都由 `QPainterPath` 在设备坐标系现画，因此放大任意倍数都重新栅格化，天然不会像素化。

### 2.2 瓦片内数据组织

每张瓦片是一个**自包含的图层集合**，按图层分层存放，每层是「几何 + 属性」的要素数组。

```
TileFile (.tsvt)  v1
├── Header
│   ├── magic "TSVT"           4 B
│   ├── version u8             = 1
│   ├── z u8, x u32, y u32     瓦片坐标
│   ├── layerCount u8
│   └── extent u32             = 4096（瓦片内局部坐标的整数上限）
├── Layer[0..n]
│   ├── name u8                枚举：0=roads 1=buildings 2=water 3=boundary 4=labels
│   ├── featureCount varint
│   └── Feature[0..m]
│       ├── geomType u8        1=LineString 2=Polygon 3=Point
│       ├── pointCount varint
│       ├── 坐标序列             varint + zigzag 增量编码（首点绝对，后续存差值）
│       ├── propsLen varint
│       └── props               键值对（见 2.3）
└── （无索引段：要素数 < 2000/瓦片，线性反序列化足够）
```

坐标采用**瓦片内局部整数坐标**（0~extent），避免每张瓦片存绝对经纬度带来的精度与体积浪费；绘制时按 `tileOrigin + local/extent * tileSpanMeters` 还原到场景坐标。

### 2.3 几何 / 属性 / 样式三分

参照 MVT 的成熟做法，**几何里不带任何颜色，样式由客户端样式表按「图层名 + 属性」决定**，这样同一份瓦片可以换主题（日间/夜间/高对比）而无需重切。

| 图层 | 几何 | 关键属性 | 用途 |
| --- | --- | --- | --- |
| `roads` | LineString | `cls`(0=主干道/1=次干道/2=支路/3=步行小径)、`mask`(通行方式位掩码)、`len`(米)、`cid`(边索引，用于实时路况着色) | 道路网 |
| `buildings` | Polygon | `kind`(教学楼/宿舍/图书馆/办公楼)、`name` | 建筑轮廓与填充 |
| `water` | Polygon | `kind`(湖/河/池)、`name` | 水面 |
| `boundary` | Polygon | `kind`(景区边界/校园边界)、`name` | 边界线（**待补充：当前仓库无边界多边形数据，见 2.7**） |
| `labels` | Point | `txt`、`rank`(0=必显 1=高优先 2=一般)、`kind` | 标注锚点与优先级 |

样式表（新增 `src/ui/map_style.h`）以 zoom 为键，给出**屏幕像素单位**的线宽/字号：

```cpp
struct LineStyle { QColor color; double widthPx; Qt::PenCapStyle cap; };
struct TextStyle { QColor color; double fontPx; bool halo; };
// zoom -> 样式；不在表内的 zoom 取最近的较小档
```

### 2.4 切片生成时机：预生成 vs 运行时生成

| 方案 | 优点 | 缺点 | 结论 |
| --- | --- | --- | --- |
| **构建期预生成**（CMake 自定义 target 调 `tools/tile_builder`） | 运行时零延迟；瓦片可入库、可 review；确定性可复现 | 站点/路网改动需重跑；瓦片文件需随包分发（体积可控：220 站点 × 6 级，估算见下） | **主方案**：路网/建筑/水域等**静态**图层用预生成 |
| **运行时生成** | 数据即改即生效；无额外产物 | 首次进入某站点有一次切片开销；需做并发与缓存 | **补充**：`boundary`（若将来接入动态数据）与「用户自定义提取的真实路网」用运行时生成 |

体积估算（可据此判断是否需要预生成全部站点）：

- 单站点路网 121 节点 / 174 条道路，`roads` 层约 **8~15 KB/瓦片（z17）**，低层级更小；
- 6 个层级 × 平均 12 张瓦片 × 12 KB ≈ **0.9 MB/站点**；220 站点全量约 **190 MB**。
- 因此**建议只预生成「演示常用站点」（如 30 个景区 + 30 个校园母站）**，其余站点首次访问时运行时切片并写入磁盘缓存（与现有 `cache/tiles` 同思路）。**（待补充：课程提交物是否有体积上限，需确认后决定预生成范围。）**

### 2.5 缩放级别与 LOD 划分

沿用现有 z13~z18 的取值区间（`src/ui/map_tiles.cpp:99-178`、`src/ui/nearby_map_widget.cpp:26-27` 的 `kZoomMin=13 / kZoomMax=18`），按「**要素类别 + 样式**」两级做 LOD：

| zoom | 覆盖范围（约） | roads 显示 | buildings | labels | 说明 |
| --- | --- | --- | --- | --- | --- |
| 13 | 城市级 | `cls ≤ 1`（主干道） | 不显示 | `rank = 0` | 只保留骨架 |
| 14 | 城区 | `cls ≤ 1` | 仅 `kind=图书馆/景点` | `rank ≤ 1` | — |
| 15 | 片区 | `cls ≤ 2` | 全部（简化轮廓） | `rank ≤ 1` | 建筑用 4 顶点近似 |
| 16 | 街区（默认） | 全部 | 全部 | `rank ≤ 2` | 与现有默认 z 对齐 |
| 17 | 校园/景区 | 全部 + 步行小径 | 全部（精细） | 全部 + 避让 | 主要使用层级 |
| 18 | 建筑级 | 全部 | 全部 | 全部 | 最深一级 |

**几何 LOD**：同一要素在不同层级的顶点数递减（Douglas-Peucker，现有 `src/ui/map_road_extractor.cpp:90-118` 已有实现可复用），容差取 `eps = 0.5 屏幕像素` 对应的瓦片单位。

**样式 LOD（解决 1.4 的线宽膨胀）**：线宽/字号**一律用屏幕像素定义**，绘制时通过 `QPainter::setWorldTransform` 的逆变换折算：

```cpp
// 屏幕像素 -> 场景单位：除以当前视图 scale
const double px = 1.0 / viewScale();
pen.setWidthF(style.widthPx * px);
```

这样放大时线变得更细的场景单位、但**屏幕宽度保持恒定**（与主流地图一致），文字同理；因此放大既清晰又不失真比例。

### 2.6 格式选型：建议与理由

| 候选 | 依赖 | 体积 | 实现成本 | 适配度 |
| --- | --- | --- | --- | --- |
| **自研二进制 TSVT（推荐）** | 无（`QByteArray` + 手写 varint/zigzag） | 最小 | 低（编解码各约 150 行） | 高：只需承载本项目自有图层，字段固定 |
| Mapbox Vector Tile (MVT, protobuf) | 需 protobuf 运行时或自写 .proto 解析 | 小 | 中高（需按 spec 实现 packed 字段、geometry command 编码） | 中：生态标准，但本项目无第三方瓦片源需要对接 |
| GeoJSON / JSON | 无（`QJsonDocument`） | 大 3~5 倍 | 最低 | 中：调试友好，可作**开发期中间格式** |
| SQLite + SpatiaLite | 需额外库 | 中 | 高 | 低：与"零依赖"原则冲突 |

**建议：主格式用自研 TSVT v1，同时保留 GeoJSON 作为调试/回退格式**（`TileSource` 接口内部自动识别 magic）。

理由：

1. 本项目瓦片**完全由自有数据生成**，不存在"必须兼容外部矢量瓦片服务"的约束，MVT 的互操作优势用不上，反而引入 protobuf 依赖。
2. 数据规模极小（单瓦片要素数 < 2000），不需要 MVT 的 `commands` 编码优化，varint + zigzag 增量已足够，且**解码逻辑 30 行可读可测**，便于课程答辩讲清"这是自研的"。
3. Qt 自带 `QByteArray`/`QDataStream`，二进制读写零依赖，符合仓库 `AGENTS.md` 的"不引入不必要依赖"取向。
4. 未来若需对接 OSM/高德矢量服务，只需新增一个 `MvtTileParser` 实现同一 `TileSource` 接口，**不推翻已有架构**。

**（待补充：高德是否提供可用的公开矢量瓦片接口及其授权条款。现有代码用的是 `webrd0x.is.autonavi.com` 栅格接口，未见矢量接口；若确认有授权，可作为「外部底图矢量源」另行接入，本次不实施。）**

### 2.7 边界数据缺口（如实说明）

当前仓库**没有任何边界/多边形数据**：`data/raw/attractions.csv` 是 459 条点要素（`qid,name,province,city,longitude,latitude,...` 18 列，仅经纬度，无几何环）；`Dataset::buildSite()`（`src/storage/dataset.cpp:110` 起）生成的是 7×7 路网网格 + 建筑点，也没有面要素。

因此验收标准中的「边界按矢量重新绘制」需要先有边界数据：**（待补充：景区/校园边界的来源与授权；若无现成数据，建议由 `Dataset` 按站点中心生成一个规则边界多边形用于演示，并在文档中明确标注为"程序生成示意边界"，不冒充真实行政边界。）**

---

## 三、客户端改造点

### 3.1 瓦片解析

新增 `src/ui/vector_tile.h / vector_tile.cpp`：

```cpp
namespace travel::ui {

enum class TileGeomType : uint8_t { LineString = 1, Polygon = 2, Point = 3 };
enum class TileLayerId : uint8_t { Roads = 0, Buildings = 1, Water = 2, Boundary = 3, Labels = 4 };

struct TileFeature {
    TileLayerId layer = TileLayerId::Roads;
    TileGeomType geom = TileGeomType::LineString;
    QVector<QPointF> points;        // 瓦片内局部坐标（0~extent）
    QHash<QString, QVariant> props; // cls / mask / name / rank / kind ...
};

struct VectorTile {
    int z = 0, x = 0, y = 0;
    int extent = 4096;
    QVector<TileFeature> features;

    static bool parse(const QByteArray& raw, VectorTile* out, QString* error);
    QByteArray serialize() const;   // 供 tools/tile_builder 使用
};

}  // namespace travel::ui
```

解析要点：**magic 校验失败一律返回 false 并给出原因**，绝不部分填充；varint/zigzag 用无符号移位读取，坐标增量累加后按 `extent` 归一。

### 3.2 按缩放级别请求与缓存瓦片

改造 `MapView`：

1. **新增 `int tileZoom()`**：由当前视图变换反推「合适的瓦片层级」——
   `zoom = round(log2(156543.03392 * cos(lat) / (metersPerPx_ ` / 视图scale`)))`，
   并夹到 `[kZoomMin, kZoomMax]`。
2. **新增 `void refreshTilesIfNeeded()`**：在 `wheelEvent` / `zoomIn` / `zoomOut` / 平移结束时调用；若 `tileZoom()` 与当前已加载层级 `loadedZoom_` 不同，则丢弃旧瓦片、按新层级重取。
3. **瓦片缓存双层**：
   - 内存：`QHash<quint64, VectorTile>`，键 `(z,x,y)` 打包成 64 位，**LRU 上限 128 张**（约 2 MB）；
   - 磁盘：`cache/tiles_v/{layerName}_{z}_{x}_{y}.tsvt`，与现有 `cache/tiles` 并列，互不冲突。
4. **请求范围**：以视口中心瓦片为中心铺 `kGridX × kGridY`（沿用 4×3），**并在可见区外多取 1 圈**用于平移预取；离屏瓦片按需淘汰。
5. **并发**：沿用 `QNetworkAccessManager` 的异步模型；本地切片直接同步读盘。所有回包带 `gen` 代号（沿用现有 `tileGen_` 模式，`src/ui/map_view.cpp:154`），代号不符直接丢弃，避免切站点后串图。

### 3.3 矢量绘制

新增 `src/ui/map_renderer.h / map_renderer.cpp`（把绘制逻辑从 `MapView` 抽出，便于单测）：

```cpp
class MapRenderer {
public:
    void setStyle(const MapStyle* style);
    // 在当前 painter 上绘制一个层级的所有要素
    void drawLayer(QPainter* p, TileLayerId layer, const VectorTile& tile,
                   const QRectF& sceneRect, double viewScale);
    // 标注避让：按 rank 从高到低贪心放置，返回实际放置成功的要素索引
    QVector<int> layoutLabels(const VectorTile& tile, const QRectF& sceneRect,
                              double viewScale, LabelGrid* grid);
};
```

绘制规则：

- **线宽**：`pen.setWidthF(style.widthPx / viewScale)` —— 屏幕像素恒定（见 2.5）。
- **线帽/连接**：`RoundCap` + `RoundJoin`（与现有 `src/ui/map_view.cpp:435` 一致，视觉延续）。
- **道路 casing**：先画 1.4 倍宽的白色描边层，再画实色层（沿用现有 `roadCasingItems_` 思路，`src/ui/map_view.cpp:433-441`）。
- **实时路况着色**：`roads` 要素带 `cid`（边索引），绘制时查 `graph.congestion(cid, clock_)` 取色，**保留现有 `updateCongestion()` 的语义**（`src/ui/map_view.cpp:701-712`），但改为「重绘受影响瓦片」而非修改图元 pen。
- **标注**：
  - 字号固定屏幕像素（如 z16 约 11 px）；
  - 按 `rank` 贪心放置，用 `LabelGrid`（复用 `dstRect.intersects()` 的网格哈希）做碰撞检测；
  - 描边光晕（halo）保证深色底图上也清晰；
  - **同一要素跨瓦片重复出现时按 `(layer, featureId)` 去重**，避免边界处文字重影。

### 3.4 降级策略

| 场景 | 降级行为 |
| --- | --- |
| 瓦片文件缺失 / 解析失败 | 用 `z-1` 的同位置瓦片放大顶替（矢量放大仍清晰，只是细节少一级），并在状态栏提示层级 |
| 连续两级都缺失 | 回退到现有 `Schematic` 纯矢量示意底图（`src/ui/map_view.cpp:195-200` 已有该分支） |
| 无网络且无本地瓦片 | 同上，`emit tileStatusChanged("离线矢量示意")` |
| `MapStyle` 缺失某 zoom 档 | 取最近较小档，缺省档位在构造时断言非空 |
| 边界数据缺失 | `boundary` 层为空即跳过，**不画假边界**；状态栏注明「边界数据未接入」 |
| 内存超限 | LRU 淘汰离屏瓦片，已加载层级优先保留中心 9 张 |

**底图取舍**：卫星影像（`AmapSatellite`）本质是栅格，无法矢量化，**保留为可选图层并明确标注"栅格，放大会模糊"**；`Amap2D` 与 `Schematic` 两个模式改为矢量瓦片驱动。这是"某项改动超出范围则单独列出建议"的部分（见 4.3）。

---

## 四、改造清单

### 4.1 需新增的文件

| 文件 | 主要改动内容 |
| --- | --- |
| `src/ui/vector_tile.h` | `VectorTile` / `TileFeature` / `TileLayerId` 定义；`parse()` / `serialize()` 声明 |
| `src/ui/vector_tile.cpp` | TSVT v1 二进制编解码：magic 校验、varint/zigzag、坐标增量还原、属性 KV 读取 |
| `src/ui/map_style.h` | `MapStyle`：zoom → 线宽/颜色/字号/LOD 过滤规则；日间/夜间两套预设 |
| `src/ui/map_style.cpp` | 样式表实现 + 缺档回退逻辑 |
| `src/ui/map_renderer.h` | `MapRenderer` 接口（`drawLayer` / `layoutLabels`） |
| `src/ui/map_renderer.cpp` | 矢量绘制：屏幕像素线宽、casing、路况着色、标注避让与去重 |
| `src/ui/tile_source.h` | 抽象接口 `TileSource`：`bool fetch(z,x,y,VectorTile*)`，便于本地/远端/调试三实现互换 |
| `src/ui/local_tile_source.cpp` | 磁盘 `.tsvt` 读取 + 内存 LRU 缓存 |
| `tools/tile_builder.cpp` | 切片器：读 `Dataset::buildSite()` 的路网/建筑/POI → 按 z13~z18 生成 TSVT（含 Douglas-Peucker 简化） |
| `tests/test_vector_tile.cpp` | 单测：编解码往返、magic 损坏、空瓦片、坐标越界、zigzag 边界值 |
| `docs/11_vector_tiles.md` | 本文档 |

### 4.2 需修改的文件

| 文件 | 主要改动内容 |
| --- | --- |
| `src/ui/map_view.h` | 新增 `loadedZoom_`、`QHash<quint64, VectorTile> tileCache_`、`MapRenderer renderer_`、`refreshTilesIfNeeded()`、`int tileZoom() const`；`tileItems_` 语义由「位图图元」改为「已加载瓦片清单」 |
| `src/ui/map_view.cpp` | `rebuild()` 改调 `refreshTilesIfNeeded()` 而非 `loadRealMapTiles()`；`wheelEvent/zoomIn/zoomOut` 末尾加 `refreshTilesIfNeeded()`；`drawRoads/drawNodes` 的几何来源由 `service_->graph()` 改为 `TileFeature`；`drawNodes()` 的字号改为屏幕像素固定；`updateCongestion()` 改为「标记受影响瓦片重绘」；`fitAll()` 里 `userZoomed_` 复位逻辑保持 |
| `src/ui/map_tiles.cpp` | 保留坐标换算与 GCJ-02 纠偏（`latLonToFracTileXY` / `metersPerPixel` / `wgs84ToGcj02` 原样复用）；`amapVectorTileUrl` 等栅格 URL 函数在矢量模式下不再用于 `Amap2D`，仅在卫星图层保留 |
| `src/ui/nearby_map_widget.cpp` | 小地图复用 `MapRenderer` 与 `TileSource`，删除自带的 `drawTiles()` 位图绘制（`:289-330`、`:417-440` 两处瓦片循环），改为矢量绘制 |
| `CMakeLists.txt` | GUI 目标追加上述 `.cpp/.h`；新增 `add_executable(tile_builder ...)`；可选新增 `add_custom_target(generate_tiles ...)` 与 `add_test(NAME vector_tile_tests ...)` |
| `src/ui/main_window.cpp` | 图例文案与图层按钮语义微调（`Schematic` 改为「矢量瓦片」）；`onRoadLayerStitched` 回调（`:605`）在矢量模式下可保留但不再依赖 |

### 4.3 超出本次范围、仅作建议（不实施）

1. **卫星影像矢量化**：不可能（本质是照片）。建议策略是「卫星图层仅作参考底图，叠加矢量路网，并在 UI 标注其栅格属性」。
2. **高德矢量瓦片服务接入**：需商务授权与密钥，且接口规格（待补充）。
3. **多分辨率瓦片打包分发**（如 pmtiles 单文件）：220 站点全量重，与课程提交体积可能冲突，待确认上限后再定。
4. **GPU 渲染管线**（QOpenGLWidget + 批量实例化）：现有要素量（单屏 < 3000 段）用 `QPainter` 已可 60 fps，暂不必引入。

### 4.4 验证清晰度的方法

**A. 目视对比（必做）**

同一站点、同一位置，分别截取 `z=16` 原生尺度与放大 `2× / 4× / 8×` 的截图，检查：
- 道路边缘是否为单像素锐利过渡（而非 3~8 px 的模糊带）；
- 标注文字放大后是否仍为矢量字形（笔画清晰、无块状马赛克）；
- 线宽是否屏幕恒定（放大后道路不该变成粗杠）。

现有截图能力可直接复用：`travel_system.exe --module=route --shot out.png`（`src/ui/main.cpp` 的 `--shot` 分支）。

**B. 客观指标（建议做，能给出数字证据）**

对截图的道路边缘做梯度分析：

```python
# 沿一条垂直于道路的扫描线取灰度，计算 10%~90% 过渡带宽度（像素）
# 位图放大：过渡带宽度随放大倍数线性增长
# 矢量重绘：过渡带宽度稳定在 1~2 px
```

- 判据：放大 4× 时，道路边缘 10%~90% 过渡带宽度 **≤ 2 px**；
- 对照：现有实现（位图插值）放大 4× 时的过渡带宽度预计在 6 px 以上；该值需按上述脚本实测后填入，本方案不预设结果。

**C. 功能回归（必做）**

- `ts_tests` / `test_member_b` / `test_member_c` 三套不回归（当前基线：`ts_tests` 117 passed、`test_member_b` 3255 通过、`test_member_c` Huffman 72.3% / LZ77 6.2%）；
- 点选吸附、起终点标记、路径高亮、时间轴路况着色、图层切换、周边小地图联动全部走一遍；
- 无网络场景验证降级（断网后应出矢量示意而非空屏）。

**D. 性能基线（建议做）**

记录单帧绘制耗时（`QElapsedTimer` 包 `drawLayer`）与瓦片命中率（内存/磁盘/缺失三档计数），确保平移时无掉帧。

---

## 五、实施顺序建议（实际执行顺序）

1. `vector_tile` 编解码 + 单测（不碰 UI，风险最低）——已按此顺序完成；
2. `tile_builder` 预生成 → **实际未采用**，改为 `TileSource` 运行时生成（理由见 6.2 第 1 条）；
3. `MapRenderer` + `map_style`，先在 `Schematic` 模式下替换现有矢量叠加层——`map_style` 已按此拆分；
4. `MapView` 接入 `TileSource` 与 `refreshTilesIfNeeded()`，打通缩放换级——已完成，方法名为 `refreshVectorTiles()`；
5. `nearby_map_widget` 复用——**未做**，见 6.2 第 3 条；
6. 指标验证与文档补充——部分完成，见 6.4 与 6.5。

---

## 附：术语与现有实现对应表

| 术语 | 本项目现有对应 | 位置 |
| --- | --- | --- |
| 瓦片尺寸 | 256×256 px | `src/ui/map_view.cpp:182-183` |
| 视口瓦片数 | 4×3 | `src/ui/map_view.cpp:44-45` |
| 缩放层级 | `siteGeoFor().zoom`（13~17） | `src/ui/map_tiles.cpp:99-178` |
| 每像素米数 | `metersPerPixel()` | `src/ui/map_tiles.cpp:65-67` |
| 坐标纠偏 | `wgs84ToGcj02()` | `src/ui/map_tiles.cpp:47-56` |
| 瓦片编号 | `latLonToFracTileXY()` | `src/ui/map_tiles.cpp:58-64` |
| 磁盘缓存 | `cache/tiles/{layer}_{z}_{x}_{y}.png` | `src/ui/map_view.cpp:345-347` |
| 折线简化 | Douglas-Peucker `simplifyPolyline()` | `src/ui/map_road_extractor.cpp:112-118` |
| 视图缩放 | `scale(1.18|1.22)` | `src/ui/map_view.cpp:729-754` |

---

## 六、实际实现记录（与第二章方案的偏差）

本节记录**落地时的真实情况**。方案里的目标没有变，但实现细节有若干处偏离，原因一并写明，
便于后来者判断哪些是刻意取舍、哪些是遗留项。

### 6.1 实际新增 / 修改的文件

| 文件 | 状态 | 说明 |
| --- | --- | --- |
| `src/ui/vector_tile.h` / `.cpp` | 新增 | TSVT v1 编解码。魔数 `TSVT` + 版本 + `z/x/y` + `extent`；varint + zigzag 增量坐标；属性 KV 用 `QDataStream` 风格的变长字符串。坐标在**编码时按整数网格量化**（`llround`），解析后是整数，这是格式设计的一部分，不是精度 bug。 |
| `src/ui/map_style.h` / `.cpp` | 新增 | 按 z13~z18 分档给出线宽 / 字号 / 描边开关 / 建筑可见层级。所有尺寸以**屏幕像素**为单位。 |
| `src/ui/map_renderer.h` / `.cpp` | 新增 | 用 `QPainterPath` 逐帧现画；`px(screenPx)` 把屏幕像素换算成场景单位；注记按 `rank` 贪心避让。 |
| `src/ui/tile_source.h` / `.cpp` | 新增 | 从 `Dataset::buildSite()` 的图结构**运行时生成**瓦片；内存 LRU + 可选磁盘缓存。 |
| `src/ui/local_tile_source.h` / `.cpp` | 新增 | `QGraphicsItem` 子类，把可见瓦片交给 `MapRenderer` 绘制。 |
| `tests/test_vector_tile.cpp` | 新增 | 40 项断言：空瓦片 / 样例往返 / 非法输入 / 层级推导单调性 / 样式单调性。 |
| `src/ui/map_view.h` / `.cpp` | 修改 | `rebuild()` 的 `Amap2D` 分支改走矢量图层；`zoomIn/zoomOut/wheelEvent/resizeEvent/showEvent` 末尾刷新瓦片；`s` 由 `metersPerPx_ * 系数` 改为 `pxToScene(1.0)`。 |
| `CMakeLists.txt` | 修改 | GUI 目标追加 5 组新源文件；新增 `test_vector_tile` 可执行与 `add_test(NAME vector_tile_unit ...)`。 |
| `src/ui/main.cpp` / `main_window.h/.cpp` | 修改 | 新增 `--zoom-steps <n>`，供多层级自检截图复现。 |

### 6.2 与方案的差异

1. **没有独立的 `tools/tile_builder` 预生成流程。** 方案 2.4 建议"预生成为主、运行时生成为辅"。
   实际实现只做了运行时生成（`TileSource::buildTile()`），因为单站点要素量很小
   （121 节点 / 174 条道路 / 20 栋建筑），一次生成整站 z13~z18 全部瓦片在毫秒级完成，
   预生成带来的收益抵不上"构建产物与数据版本不一致"的风险。
   若将来接入真实 POI 与完整路网（要素量上千倍），再补 `tile_builder` 是合理的。
2. **没有接高德矢量瓦片服务。** 与 4.3 第 2 条一致：需要商务授权与密钥，本次未做，
   矢量几何仍来自本地 `Dataset::buildSite()` 的合成路网。
3. **`nearby_map_widget`（周边小地图）未改造。** 它仍是栅格瓦片绘制。
   原因是本次验收聚焦主地图；小地图的改造路径与大图相同，属于可直接复用的后续工作。
4. **注记去重未按 `(layer, featureId)` 跨瓦片做。** 实际做法是**每帧共享一张占位表**
   （`MapRenderer::beginFrame()` 清空、`occupied_` 累积），跨瓦片天然互斥；
   但同一要素若同时落在两张瓦片里，仍可能各画一次。当前瓦片按要素中心归属划分，
   一个要素只进一张瓦片，故未出现重影；接真实数据后需要补 ID 去重。
5. **降级策略只实现了「缺片回退到 Schematic」一级。** 方案里的「用 z-1 瓦片顶替」未实现，
   因为运行时生成不会失败（不依赖网络/磁盘）。
6. **线宽与字号的换算方式。** 方案写的是 `widthPx / viewScale`，实现写在
   `MapRenderer::px()` 里，语义相同；但**画在哪套坐标系**曾走过弯路，见 6.3。

### 6.3 实现中踩到的坑（对后来者的提醒）

1. **两套坐标系不能混用。** 路网场景坐标是 `mapPoint(x, y) = (x, -y)`（y 为负半平面），
   栅格瓦片的 `mapBounds_` 是 `(0, 0, W, H)`（y 为正半平面）。最初让矢量世界矩形
   与 `mapBounds_` 取并集，世界矩形被撑大一倍，几何压到角落，表现为**底图整片空白**。
   正确做法：矢量模式下用路网节点真实包围盒重建 `mapBounds_`，与栅格矩形**完全解耦**。
2. **`focusScenePos_` 也不能混进包围盒。** 它可能来自旧的栅格坐标系。实测把焦点并入后，
   纵向包围盒翻倍，放大后视野中心正好落在空白处（截图只剩几个节点圆点）。
3. **`QGraphicsItem::paint()` 的 painter 已带「场景 → 设备」变换**，不要在
   `paint()` 里 `setWorldTransform()` 覆盖它；把「瓦片局部 → 场景」的矩阵传给
   `MapRenderer` 即可，缩放由 Qt 负责。
4. **注记层的显示开关与「设施注记开关」是两个概念。** 早期把
   `showFacilityLabels_`（默认 false）直接接到整个注记层，导致所有注记都不显示。
   已拆分：注记层始终绘制，`setShowFacilityLabels()` 只控制 rank>=5 的设施注记。
5. **建筑要先于道路绘制**，否则楼块盖住路面，路网出现断口；同时建筑半边长要落在
   「能看见但不吞掉道路」的区间（当前 11~20 场景单位，节点间距 92）。

### 6.4 实测结果

运行：`travel_system.exe --module=route --zoom-steps <n> --shot out.png`
（`--zoom-steps` 以 1.22 倍逐级放大，`n=0/3/6/9/12` 分别覆盖 z13~z18 区间）。

| 缩放档 | 已加载瓦片 | 场景/屏幕比例 | 观察结果 |
| --- | --- | --- | --- |
| 0 档（fitAll） | 4 张 z14 | 0.44 | 道路、节点、注记正常；建筑按 LOD 不显示 |
| +6 档 | 36 张 z16 | 1.46 | 路网锐利无马赛克；线宽未膨胀；建筑出现 |
| +9 档 | 30 张 z16 | 2.17 | 同上，注记避让生效 |
| +12 档 | 30 张 z16 | 3.23 | 单像素级锐利边缘；线宽仍为屏幕恒定值 |

- 启动到出图的墙钟时间：约 4.0 s（含 Qt 初始化与 30 张瓦片生成），
  `--zoom-steps 0/3/6/9/12` 之间无差异（4.0±0.2 s），说明换级不引入可感知停顿。
- 瓦片层级切换阈值：`chooseTileZoom()` 按「屏幕宽度 / 256」取 2 的幂次，
  视野每翻一倍升一级，落在 `[z13, z18]`。
- 单元测试：`test_vector_tile.exe` → **通过 40 项，失败 0 项**。
- 回归：`ts_tests` **117 passed / 0 failed**；`test_member_b` **3255 通过 / 0 失败**；
  `test_member_c` Huffman 72.3%、LZ77 6.2%，均 `校验=PASS`。

### 6.5 仍然存在的限制

1. 卫星图层（`AmapSatellite`）仍是栅格，放大必然模糊——这是影像数据的本质，无法矢量化。
2. `Schematic`（纯路网）模式仍走原来的 `drawRoads()` 直接绘制图元，未切换到矢量瓦片管线；
   两条路径并存，行为一致但存在重复代码。
3. 建筑是数据模型里的「点 + 固定半边长」生成的方块，不是真实轮廓；
   接入真实建筑轮廓需要 `(待补充)` 来源的矢量面数据。
4. 预生成覆盖范围与提交物体积上限仍为 `(待补充)`：当前运行时生成，不产生提交物。
