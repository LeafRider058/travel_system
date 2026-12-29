// tests/test_vector_tile.cpp
// 矢量瓦片（TSVT v1）编解码与层级选择单元测试。
//
// 功能：
//   1. 校验空瓦片、单要素、多要素的 serialize -> parse 往返一致；
//   2. 校验非法输入（空数据、错误魔数、截断字节）返回 false 且不污染输出；
//   3. 校验 chooseTileZoom() 的层级推导单调性；
//   4. 校验 MapStyle::forZoom() 的关键档位约束（线宽字号随层级不倒退）；
//   5. 校验占位图识别、卫星层级夹取与折线平滑/精简；
//   6. 校验 TileSource 的 graphKey 缓存失效（站点切换时图对象地址不变）。
// 时间复杂度：O(要素点数)，与生产路径同阶。
// 空间复杂度：O(要素点数)。
// 边界条件：空瓦片、非法魔数、截断数据、极端缩放比。
#include <cmath>
#include <cstdio>
#include <string>

#include <QByteArray>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QString>

#include "core/multimodal.h"
#include "core/shortest_path.h"
#include "map_landuse_extractor.h"
#include "map_quality.h"
#include "map_renderer.h"
#include "map_road_extractor.h"
#include "map_style.h"
#include "map_tiles.h"
#include "storage/dataset.h"
#include "tile_source.h"
#include "vector_tile.h"

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool ok, const std::string& what) {
    if (ok) {
        ++g_passed;
    } else {
        ++g_failed;
        std::printf("  FAIL  %s\n", what.c_str());
    }
}

bool nearly(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

travel::ui::VectorTile makeSampleTile() {
    using namespace travel::ui;
    VectorTile t;
    t.z = 16;
    t.x = 3;
    t.y = 2;

    TileFeature road;
    road.layer = TileLayerId::Roads;
    road.geom = TileGeomType::LineString;
    road.points.append(QPointF(0.0, 0.0));
    road.points.append(QPointF(1024.5, 512.25));
    road.points.append(QPointF(4096.0, 4096.0));
    road.props.insert(QStringLiteral("cls"), 1);
    road.props.insert(QStringLiteral("eid"), 42);
    road.props.insert(QStringLiteral("name"), QStringLiteral("观景大道"));
    t.features.append(road);

    TileFeature building;
    building.layer = TileLayerId::Buildings;
    building.geom = TileGeomType::Polygon;
    building.points.append(QPointF(100.0, 100.0));
    building.points.append(QPointF(200.0, 100.0));
    building.points.append(QPointF(200.0, 200.0));
    building.points.append(QPointF(100.0, 200.0));
    building.props.insert(QStringLiteral("name"), QStringLiteral("图书馆"));
    t.features.append(building);

    TileFeature label;
    label.layer = TileLayerId::Labels;
    label.geom = TileGeomType::Point;
    label.points.append(QPointF(2048.0, 2048.0));
    label.props.insert(QStringLiteral("name"), QStringLiteral("中心广场"));
    label.props.insert(QStringLiteral("rank"), 1);
    t.features.append(label);

    return t;
}

void testEmptyTileRoundTrip() {
    using namespace travel::ui;
    VectorTile t;
    t.z = 14;
    t.x = 0;
    t.y = 1;

    const QByteArray bytes = t.serialize();
    check(!bytes.isEmpty(), "空瓦片序列化后不应为空");

    VectorTile back;
    QString err;
    check(VectorTile::parse(bytes, &back, &err), "空瓦片解析应成功");
    check(back.z == 14 && back.x == 0 && back.y == 1, "空瓦片 z/x/y 应往返一致");
    check(back.extent == VectorTile::kExtent, "空瓦片 extent 应为默认值");
    check(back.features.isEmpty(), "空瓦片解析后不应含要素");
}

void testSampleTileRoundTrip() {
    using namespace travel::ui;
    const VectorTile src = makeSampleTile();
    const QByteArray bytes = src.serialize();

    VectorTile back;
    QString err;
    check(VectorTile::parse(bytes, &back, &err), "样例瓦片解析应成功");
    check(back.z == src.z && back.x == src.x && back.y == src.y, "样例瓦片 z/x/y 应往返一致");
    check(back.features.size() == src.features.size(), "样例瓦片要素数应往返一致");
    if (back.features.size() != src.features.size()) return;

    for (int i = 0; i < src.features.size(); ++i) {
        const TileFeature& a = src.features[i];
        const TileFeature& b = back.features[i];
        check(a.layer == b.layer, "要素 layer 应往返一致");
        check(a.geom == b.geom, "要素 geom 应往返一致");
        check(a.points.size() == b.points.size(), "要素点数应往返一致");
        if (a.points.size() != b.points.size()) continue;
        // 坐标在编码时按整数网格量化（llround），因此往返后应等于「四舍五入后的值」。
        bool same = true;
        for (int k = 0; k < a.points.size(); ++k) {
            const double ex = static_cast<double>(std::llround(a.points[k].x()));
            const double ey = static_cast<double>(std::llround(a.points[k].y()));
            if (!nearly(ex, b.points[k].x()) || !nearly(ey, b.points[k].y())) {
                same = false;
                break;
            }
        }
        check(same, "要素坐标应按整数网格量化后往返一致");
        check(a.props.size() == b.props.size(), "要素属性数应往返一致");
        check(a.props.value(QStringLiteral("name")).toString() ==
                  b.props.value(QStringLiteral("name")).toString(),
              "要素 name 属性应往返一致");
    }

    // 编码结果必须是确定性的：同一输入两次序列化字节完全一致。
    check(src.serialize() == bytes, "同一瓦片两次序列化应字节一致");
}

void testInvalidInput() {
    using namespace travel::ui;

    VectorTile out;
    QString err;

    err.clear();
    check(!VectorTile::parse(QByteArray(), &out, &err), "空数据应解析失败");
    check(!err.isEmpty(), "空数据应给出错误信息");

    err.clear();
    check(!VectorTile::parse(QByteArray("XXXX\x01\x00\x00\x00", 8), &out, &err),
          "错误魔数应解析失败");
    check(!err.isEmpty(), "错误魔数应给出错误信息");

    const QByteArray good = makeSampleTile().serialize();
    const QByteArray truncated = good.left(good.size() / 2);
    err.clear();
    check(!VectorTile::parse(truncated, &out, &err), "截断数据应解析失败");
}

void testChooseTileZoom() {
    using namespace travel::ui;
    const QRectF world(0.0, 0.0, 1840.0, 1800.0);

    // 视野越大需要的层级越低；同一世界矩形下 scale 增大，层级应单调不减。
    int prev = -1;
    bool monotonic = true;
    for (double scale = 0.2; scale <= 8.0; scale *= 1.5) {
        const int z = chooseTileZoom(world, scale);
        if (z < kVectorZoomMin || z > kVectorZoomMax) monotonic = false;
        if (prev > z) monotonic = false;
        prev = z;
    }
    check(monotonic, "chooseTileZoom 应随 scale 单调不减且落在 [min,max]");

    check(chooseTileZoom(world, 0.0) == kVectorZoomMin, "scale=0 应取下界层级");
    check(chooseTileZoom(world, 1e9) == kVectorZoomMax, "超大 scale 应取上界层级");
    check(chooseTileZoom(QRectF(), 1.0) == kVectorZoomMin, "空世界矩形应取下界层级");
}

void testMapStyleMonotonic() {
    using namespace travel::ui;
    bool widthsOk = true;
    bool labelsOk = true;
    for (int z = kVectorZoomMin; z <= kVectorZoomMax; ++z) {
        const MapStyle s = MapStyle::forZoom(z);
        if (s.mainCorePx <= 0.0 || s.minorCorePx <= 0.0) widthsOk = false;
        if (s.mainCorePx < s.minorCorePx) widthsOk = false;
        if (s.labelPx <= 0.0) labelsOk = false;
        // 低层级不应开启描边（描边在细线上会糊成一片）
        if (z <= 14 && s.drawCasing) widthsOk = false;
    }
    check(widthsOk, "各地图样式的线宽应恒正、主干不细于次要、低层级不描边");
    check(labelsOk, "各地图样式的字号应恒正");

    const MapStyle lo = MapStyle::forZoom(kVectorZoomMin);
    const MapStyle hi = MapStyle::forZoom(kVectorZoomMax);
    check(hi.mainCorePx >= lo.mainCorePx, "高层级主干线宽不应小于低层级");
    check(hi.labelPx >= lo.labelPx, "高层级字号不应小于低层级");
}

void testRasterZoomClamp() {
    using namespace travel::ui;
    // 基准层级为 16 时：低于 16 的请求夹到 16，高于 18 的夹到 18。
    check(clampRasterZoom(14, 16) == 16, "低于基准层级应被抬到基准层级");
    check(clampRasterZoom(16, 16) == 16, "基准层级本身应保持");
    check(clampRasterZoom(17, 16) == 17, "基准与上限之间应保持");
    check(clampRasterZoom(25, 16) == 18, "超过上限应夹到 18（z19 只有占位图）");
    check(clampRasterZoom(18, 12) == 18, "基准层级过低时也不应破坏上限");
    // 单调性：want 递增时输出不应下降。
    bool monotonic = true;
    int prev = -1;
    for (int want = 0; want <= 30; ++want) {
        const int z = clampRasterZoom(want, 16);
        if (prev > z) monotonic = false;
        if (z < kRasterZoomMin || z > kRasterZoomMax) monotonic = false;
        prev = z;
    }
    check(monotonic, "clampRasterZoom 应单调不减且恒在 [min,max]");
}

void testPlaceholderDetection() {
    using namespace travel::ui;
    // 纯色图 = 占位图（高德实测 z19 整块仅 20~30 种颜色）
    QImage flat(256, 256, QImage::Format_RGB32);
    flat.fill(QColor(129, 135, 120));
    check(isPlaceholderTile(flat), "纯色瓦片应被判为占位图");

    // 噪声图 = 真实影像（对比度楰不但颜色丰富）
    QImage noise(256, 256, QImage::Format_RGB32);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const int v = (x * 7 + y * 13) % 256;
            noise.setPixel(x, y, qRgb(v, (v * 3) % 256, (v * 5) % 256));
        }
    }
    check(!isPlaceholderTile(noise), "颜色丰富的影像不应被当作占位图");

    // 两种色的楼块图：主色占比 50%，不应误判
    QImage checker(256, 256, QImage::Format_RGB32);
    checker.fill(QColor(200, 200, 200));
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            if (((x / 8) + (y / 8)) % 2 == 0) checker.setPixel(x, y, qRgb(10, 90, 40));
        }
    }
    check(!isPlaceholderTile(checker), "两种色的真实地表不应被当作占位图");

    check(!isPlaceholderTile(QImage()), "空图不应被判为占位图");
}

void testTileSourceGraphKeyInvalidation() {
    using namespace travel::ui;
    // 站点切换时 RouteService::graph_ 是成员对象，就地重建后地址不变，
    // 因此缓存失效必须依赖 graphKey（站点号 / 自定义定位序号）。
    ts::DirectedGraph g;
    const int a = g.addNode("A", 0.0, 0.0, ts::NodeKind::Intersection);
    const int b = g.addNode("B", 100.0, 0.0, ts::NodeKind::Intersection);
    // 低层级只保留主干道（mask 含 kModeShuttle），故这里按主干道建边。
    g.addEdge(a, b, 100.0, 1.4, ts::kModeShuttle, 1.0, 1.0, true);

    TileSource src;
    src.setDiskCacheDir(QString());  // 不读磁盘，只走内存 + 即时生成
    const QRectF world(-10.0, -10.0, 120.0, 120.0);
    src.setGraph(&g, world, 7);

    VectorTile t1;
    check(src.tile(kVectorZoomMin, 0, 0, &t1, nullptr, nullptr), "首张瓦片应生成成功");
    check(!t1.features.isEmpty(), "首张瓦片应含道路要素");
    check(src.memoryTileCount() == 1, "生成后应回填一张内存瓦片");

    bool fromMemory = false;
    VectorTile t2;
    src.tile(kVectorZoomMin, 0, 0, &t2, nullptr, &fromMemory);
    check(fromMemory, "同一 graphKey 下再次取瓦片应命中内存缓存");

    // 图指针与世界矩形都没变，只有内容标识变了 —— 必须清缓存。
    src.setGraph(&g, world, 8);
    check(src.memoryTileCount() == 0, "graphKey 变化应清空瓦片缓存");
    fromMemory = false;
    VectorTile t3;
    src.tile(kVectorZoomMin, 0, 0, &t3, nullptr, &fromMemory);
    check(!fromMemory, "graphKey 变化后不应再命中旧站点的瓦片");

    // 重复设置同一 graphKey 不应无谓清缓存（否则每帧都可能重建）。
    src.setGraph(&g, world, 8);
    check(src.memoryTileCount() == 1, "graphKey 未变时不应清空缓存");

    // clear() 之后必须回到初始态，避免下次 setGraph 误命中。
    src.clear();
    check(src.memoryTileCount() == 0, "clear() 应清空瓦片缓存");
    check(src.worldRect().isEmpty(), "clear() 应清空世界矩形");
}

void testPolylineSmoothing() {
    using namespace travel::ui;
    // 直线：平滑后仍应在同一条线上（不弯曲）
    const std::vector<QPointF> line{QPointF(0, 0), QPointF(10, 0), QPointF(20, 0), QPointF(30, 0)};
    const std::vector<QPointF> smoothedLine = smoothRoadPolyline(line, 2, 0.2);
    check(smoothedLine.size() >= 2, "直线平滑后不应退化为空");
    bool straight = true;
    for (const QPointF& p : smoothedLine) {
        if (std::fabs(p.y()) > 1e-6) straight = false;
        if (p.x() < -1e-6 || p.x() > 30.0 + 1e-6) straight = false;
    }
    check(straight, "共线的直线平滑后应仍为直线，不得越界");

    // 90 度台阶：角切后应产生斜边（出现非整数坐标），且端点保持
    const std::vector<QPointF> stair{QPointF(0, 0), QPointF(5, 0), QPointF(5, 5), QPointF(10, 5)};
    const std::vector<QPointF> cs = chaikinSmooth(stair, 2);
    check(cs.size() > stair.size(), "角切应增加点数");
    check(nearly(cs.front().x(), 0.0) && nearly(cs.front().y(), 0.0), "角切应保持首端点");
    check(nearly(cs.back().x(), 10.0) && nearly(cs.back().y(), 5.0), "角切应保持末端点");
    bool hasDiagonal = false;
    for (const QPointF& p : cs) {
        if (std::fabs(p.x() - 5.0) > 1e-6 && std::fabs(p.y() - 5.0) > 1e-6) hasDiagonal = true;
    }
    check(hasDiagonal, "角切应把 90 度转折变成斜边");

    // 精简：共线中间点应被去掉
    const std::vector<QPointF> many{QPointF(0, 0), QPointF(1, 0), QPointF(2, 0),
                                    QPointF(3, 0), QPointF(4, 0), QPointF(5, 0)};
    const std::vector<QPointF> simplified = simplifyPolyline(many, 0.5);
    check(simplified.size() == 2, "共线折线应被精简为两端点");
    check(simplified.size() == 2 && nearly(simplified.front().x(), 0.0) &&
              nearly(simplified.back().x(), 5.0),
          "精简后应保留首尾点");

    // 边界：空折线、单点、两点不应崩
    check(smoothRoadPolyline({}, 2, 0.6).empty(), "空折线平滑应为空");
    check(smoothRoadPolyline({QPointF(1, 1)}, 2, 0.6).size() == 1, "单点折线应原样返回");
    check(smoothRoadPolyline({QPointF(0, 0), QPointF(1, 1)}, 2, 0.6).size() == 2,
          "两点折线应原样返回");
}

// ---------------------------------------------------------------------------
// 路网拼图 -> 场景坐标 对齐
// 回归点：路网整体相对卫星影像平移（偏移量随站点而变）就是漏了这一步。
// ---------------------------------------------------------------------------
void testStitchLocalToScene() {
    using namespace travel::ui;
    // 提取器输出 (x, -y*像素)：拼图左上角对应局部 (0,0)。
    // 场景坐标 = (x + ox, -y + oy)。
    QPointF p = stitchLocalToScene(10.0, 20.0, 100.0, -50.0);
    check(nearly(p.x(), 110.0), "局部 x 应叠加原点 x");
    check(nearly(p.y(), -70.0), "局部 y 取负后叠加原点 y");

    // 原点为 (0,0)（纯矢量路径）时应只做 y 取负，不做平移。
    p = stitchLocalToScene(3.0, 4.0, 0.0, 0.0);
    check(nearly(p.x(), 3.0) && nearly(p.y(), -4.0), "零原点应等价于纯 y 取负");

    // 平局：局部原点正好落在 gridOrigin 上时，结果就是 gridOrigin。
    p = stitchLocalToScene(0.0, 0.0, -528.23, -1056.46);
    check(nearly(p.x(), -528.23) && nearly(p.y(), -1056.46), "局部原点应映射到 gridOrigin");

    // 负坐标：提取器可能出现负的局部坐标（轴对齐包围盒外扩），不能把符号弄反。
    p = stitchLocalToScene(-8.0, -8.0, 100.0, 200.0);
    check(nearly(p.x(), 92.0) && nearly(p.y(), 208.0), "负局部坐标应只做平移与取反");
}

// ---------------------------------------------------------------------------
// 矢量渲染器 painter 状态栈平衡 & 长边跨瓦片裁剪
// 回归点：MapRenderer::drawRoads 多调了一次 painter->restore()，导致缩放后多瓦片
// 绘制把视图变换栈弹坏、线路与底图错位；以及端点在瓦片外的长路段在高缩放下消失。
// ---------------------------------------------------------------------------
void testRendererPainterStackBalance() {
    using namespace travel::ui;
    QImage canvas(128, 128, QImage::Format_ARGB32);
    canvas.fill(Qt::white);

    VectorTile tile;
    tile.z = 16;
    TileFeature road;
    road.layer = TileLayerId::Roads;
    road.geom = TileGeomType::LineString;
    road.points = {QPointF(100, 100), QPointF(3900, 3900)};
    road.props.insert(QStringLiteral("cls"), 1);
    tile.features.append(road);

    MapRenderer renderer;
    renderer.setStyle(MapStyle::forZoom(16));
    renderer.setViewScale(2.5);

    QPainter painter(&canvas);
    QTransform expected;
    expected.translate(17.0, 23.0);
    expected.scale(2.5, 2.5);
    painter.setWorldTransform(expected);

    painter.save();
    for (int i = 0; i < 4; ++i) {
        QTransform t;
        t.scale(1.0 / 64.0, 1.0 / 64.0);
        renderer.drawLayer(&painter, TileLayerId::Roads, tile, t);
    }
    const QTransform afterDraw = painter.worldTransform();
    painter.restore();
    const QTransform afterOuterRestore = painter.worldTransform();
    painter.end();

    check(nearly(afterDraw.m11(), expected.m11()) && nearly(afterDraw.dx(), expected.dx()) &&
              nearly(afterDraw.dy(), expected.dy()),
          "连续绘制多张道路瓦片后 painter 变换矩阵不得被破坏");
    check(nearly(afterOuterRestore.m11(), expected.m11()) &&
              nearly(afterOuterRestore.dx(), expected.dx()),
          "外层 save/restore 必须保持配对");
}

void testTileSourceLongEdgeCrossing() {
    using namespace travel::ui;
    ts::DirectedGraph g;
    const int a = g.addNode("L", 0.0, -50.0, ts::NodeKind::Intersection);
    const int b = g.addNode("R", 100.0, -50.0, ts::NodeKind::Intersection);
    g.addEdge(a, b, 100.0, 4.0, ts::kModeShuttle, 1.0, 1.0, true);

    TileSource src;
    src.setDiskCacheDir(QString());
    const QRectF world(0.0, 0.0, 100.0, 100.0);
    src.setGraph(&g, world, 42);

    // z15 为 4x4 瓦片，每片宽 25；线段 y=50 水平贯穿 (0,2), (1,2), (2,2), (3,2)
    VectorTile midTile;
    check(src.tile(15, 1, 2, &midTile, nullptr, nullptr), "中间瓦片应生成成功");
    bool hasRoad = false;
    for (const TileFeature& f : midTile.features) {
        if (f.layer == TileLayerId::Roads) hasRoad = true;
    }
    check(hasRoad, "两端点均在瓦片外的跨片道路必须被包含在中间瓦片中");
}

// ---------------------------------------------------------------------------
// 真实路网提取器：闭合环路、虚线步道桥接、邻近分量缝合
// ---------------------------------------------------------------------------
void testRoadExtractorImprovements() {
    using namespace travel::ui;
    ts::SiteInfo site;
    site.index = 0;
    site.name = "测试景区";
    site.kind = ts::SiteKind::Scenic;

    // 1. 纯闭合环路（无任何路口，像素全为 deg==2）
    {
        QImage img(320, 320, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(QPen(QColor(255, 180, 60, 255), 5));
        p.drawEllipse(QRect(60, 60, 200, 200));
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 1.5, site, &g, &pois);
        check(ok, "纯闭合环路应能成功提取");
        check(g.nodeCount() >= 6 && g.edgeCount() >= 6, "纯闭合环路应保留完整环状拓扑");
    }

    // 2. 虚线盘山步道（20px 实段 + 6px 间隔，类似黄山）
    {
        QImage img(360, 300, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(QPen(QColor(240, 240, 240, 255), 3));
        for (int x = 30; x <= 290; x += 26) {
            p.drawLine(x, 150, x + 20, 150);
        }
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 2.0, site, &g, &pois);
        check(ok, "虚线步道（6px 间隔）应被方向桥接并成功提取");
        double minX = 1e18, maxX = -1e18;
        for (int i = 0; i < g.nodeCount(); ++i) {
            minX = std::min(minX, g.node(i).x);
            maxX = std::max(maxX, g.node(i).x);
        }
        check((maxX - minX) >= 450.0, "虚线步道桥接后应覆盖整条路线跨度");
    }

    // 3. 两个被 14px 缝隙隔开的道路片区（类似桥梁/大门中断）
    {
        QImage img(360, 300, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(QPen(QColor(255, 190, 70, 255), 4));
        // 左侧片区 x in [40, 160]
        p.drawLine(40, 100, 160, 100);
        p.drawLine(40, 180, 160, 180);
        p.drawLine(100, 80, 100, 200);
        // 右侧片区 x in [174, 300]（与左侧间隔 14px）
        p.drawLine(174, 100, 300, 100);
        p.drawLine(174, 180, 300, 180);
        p.drawLine(240, 80, 240, 200);
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 1.0, site, &g, &pois);
        check(ok, "被 14px 间隔分开的两个片区应提取成功");
        double minX = 1e18, maxX = -1e18;
        for (int i = 0; i < g.nodeCount(); ++i) {
            minX = std::min(minX, g.node(i).x);
            maxX = std::max(maxX, g.node(i).x);
        }
        check(minX <= 55.0 && maxX >= 285.0, "14px 间隔缝合后左右两片路网应全部保留");
    }

    // 4. 盘山急弯虚线步道（90° 折返 + 6px 间隔）与被 70px 峡谷隔开的次分量保留
    {
        QImage img(360, 340, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(QPen(QColor(240, 240, 240, 255), 3));
        // 水平虚线段 -> 90° 转折向下虚线段（模拟泰山/黄山盘山急弯）
        for (int x = 30; x <= 160; x += 26) {
            p.drawLine(x, 60, x + 20, 60);
        }
        for (int y = 66; y <= 210; y += 26) {
            p.drawLine(182, y, 182, y + 20);
        }
        // 另一侧被 75px 峡谷隔开的独立游览支线（长度 120px，应完整保留渲染）
        p.drawLine(265, 80, 265, 220);
        p.drawLine(265, 150, 325, 150);
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 1.0, site, &g, &pois);
        check(ok, "盘山急弯虚线 + 独立支线应提取成功");
        double maxX = -1e18, maxY = -1e18;
        for (int i = 0; i < g.nodeCount(); ++i) {
            maxX = std::max(maxX, g.node(i).x);
            maxY = std::max(maxY, -g.node(i).y);
        }
        check(maxY >= 200.0, "盘山 90° 急弯虚线应成功桥接至底部");
        check(maxX >= 310.0, "被峡谷隔开的有规模支线应保留在路网中");
    }

    // 5. 真实路网三级道路分级、空间差异化拥堵与分层图混合交通验证
    {
        QImage img(480, 380, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        // 宽主干道（高德暖黄色，横贯与环线）
        p.setPen(QPen(QColor(248, 196, 86, 255), 8));
        p.drawLine(30, 80, 450, 80);
        p.drawLine(30, 300, 450, 300);
        p.drawLine(80, 80, 80, 300);
        p.drawLine(400, 80, 400, 300);
        // 中等次干道（白色 5px）
        p.setPen(QPen(QColor(250, 250, 250, 255), 5));
        p.drawLine(180, 80, 180, 300);
        p.drawLine(300, 80, 300, 300);
        p.drawLine(80, 190, 400, 190);
        // 细步行小道（白色 2px 内部连接支路与断头步道）
        p.setPen(QPen(QColor(245, 245, 245, 255), 2));
        p.drawLine(180, 135, 300, 135);
        p.drawLine(180, 245, 300, 245);
        p.drawLine(240, 135, 240, 245);
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 3.0, site, &g, &pois);
        check(ok, "多等级混合路网测试图应提取成功");

        int cls0 = 0, cls1 = 0, cls2 = 0;
        double minC8 = 1.0, maxC8 = 0.0;
        double minC12 = 1.0, maxC12 = 0.0;
        for (int e = 0; e < g.edgeCount(); ++e) {
            const uint8_t rc = g.edge(e).roadClass;
            if (rc == 0) ++cls0;
            else if (rc == 1) ++cls1;
            else ++cls2;
            const double c8 = g.congestion(e, 8.0 * 3600.0);
            const double c12 = g.congestion(e, 12.5 * 3600.0);
            minC8 = std::min(minC8, c8);
            maxC8 = std::max(maxC8, c8);
            minC12 = std::min(minC12, c12);
            maxC12 = std::max(maxC12, c12);
        }
        check(cls2 > 0 && cls0 > 0, "提取路网应同时具备主干道(电瓶车/快行)与纯步行小道");
        check((maxC8 - minC8) >= 0.18, "早高峰提取路网不同道路的拥堵度应有明显空间差异");
        check((maxC12 - minC12) >= 0.15, "午间提取路网应有局部热点缓行与外围畅通差异");

        // 选最左与最右节点做混合交通 vs 纯步行对比
        int leftId = 0, rightId = 0;
        for (int i = 1; i < g.nodeCount(); ++i) {
            if (g.node(i).x < g.node(leftId).x) leftId = i;
            if (g.node(i).x > g.node(rightId).x) rightId = i;
        }
        ts::MultiModalSolver mm(&g);
        mm.setFastMode(ts::kModeShuttle);
        const ts::RouteResult rm = mm.solve(leftId, rightId, 11.0 * 3600.0);
        ts::ShortestPathSolver sp(&g);
        const ts::RouteResult rw = sp.dijkstra(leftId, rightId, ts::Metric::Time, ts::kModeWalk,
                                               11.0 * 3600.0);
        bool usedShuttle = false;
        for (int i = 0; i < rm.modes.size(); ++i) {
            if (rm.modes[i] == ts::kModeShuttle) usedShuttle = true;
        }
        check(rm.found && rw.found, "提取路网上的混合交通与纯步行查询均应成功");
        check(usedShuttle, "提取路网上的长途混合交通方案应实际使用电瓶车路段");
        check(rm.cost + 10.0 < rw.cost, "提取路网上的混合交通方案应明显快于纯步行");
    }

    // 6. 隔水/隔谷的两条平行山路（相距 36px）绝不能被跨水假直线强行桥接
    {
        QImage img(360, 260, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(QPen(QColor(245, 245, 245, 255), 4));
        // 北岸道路 y=80（带支路，成为主分量）
        p.drawLine(40, 80, 320, 80);
        p.drawLine(120, 40, 120, 80);
        p.drawLine(240, 40, 240, 80);
        // 南岸道路 y=116（与北岸隔 36px 水面平行）
        p.drawLine(40, 116, 320, 116);
        p.drawLine(180, 116, 180, 180);
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 2.0, site, &g, &pois);
        check(ok, "隔水双岸平行路网应提取成功");
        bool crossedWater = false;
        for (int e = 0; e < g.edgeCount(); ++e) {
            const auto& ed = g.edge(e);
            const double ya = -g.node(ed.u).y / 2.0;
            const double yb = -g.node(ed.v).y / 2.0;
            if ((ya <= 86.0 && yb >= 110.0) || (yb <= 86.0 && ya >= 110.0)) {
                crossedWater = true;
                break;
            }
        }
        check(!crossedWater, "相距 36px 的隔水平行路绝不能被跨水假桥接直线相连");
    }

    // 7. 高德纯路网图层叠加的浅蓝色轮渡/游船航线（如鼓浪屿海峡、西湖航线）必须被过滤，不得抽出水上道路
    {
        QImage img(360, 260, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        // 真实陆地白色/灰白街道（左侧岛屿路网）
        p.setPen(QPen(QColor(224, 224, 212, 255), 5));
        p.drawLine(30, 70, 140, 70);
        p.drawLine(30, 140, 140, 140);
        p.drawLine(30, 200, 140, 200);
        p.drawLine(50, 50, 50, 220);
        p.drawLine(110, 50, 110, 220);
        // 浅蓝色水上轮渡航线（高德实测 RGB 192,216,240 / 208,224,232）横穿右侧开阔水域
        p.setPen(QPen(QColor(192, 216, 240, 255), 4));
        p.drawLine(140, 130, 330, 130);
        p.setPen(QPen(QColor(208, 224, 232, 255), 4));
        p.drawLine(140, 170, 330, 170);
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 2.0, site, &g, &pois);
        check(ok, "含水上轮渡航线的海岛路网应正常提取陆地道路");
        bool hasFerryNode = false;
        for (int i = 0; i < g.nodeCount(); ++i) {
            const double px = g.node(i).x / 2.0;
            if (px > 160.0) {
                hasFerryNode = true;
                break;
            }
        }
        check(!hasFerryNode, "浅蓝色水上轮渡/游船航线应被完全过滤，不得在开阔水面生成道路节点");
    }

    // 7. 大画幅四象限路网（含被峡谷分隔的独立景区片区）：验证地标与服务设施均匀覆盖全部 4 个象限
    {
        QImage img(2048, 1536, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setPen(QPen(QColor(235, 225, 200, 255), 5, Qt::SolidLine, Qt::RoundCap));
        // 左上 + 右上 + 左下连通主网
        for (int y : {220, 420, 620}) p.drawLine(140, y, 1800, y);
        for (int x : {220, 520, 820, 1220, 1560}) p.drawLine(x, 180, x, 660);
        for (int y : {940, 1140, 1340}) p.drawLine(140, y, 860, y);
        for (int x : {220, 520, 820}) p.drawLine(x, 620, x, 1380);
        // 右下独立景区片区（模拟被索道/峡谷分隔的另一片游览区）
        for (int y : {1020, 1200, 1360}) p.drawLine(1220, y, 1780, y);
        for (int x : {1280, 1500, 1720}) p.drawLine(x, 980, x, 1400);
        p.end();

        ts::DirectedGraph g;
        ts::ArrayList<ts::PoiInfo> pois;
        const bool ok = MapRoadExtractor::extractFromRoadOnlyLayer(img, 2.0, site, &g, &pois);
        check(ok, "2048x1536 大画幅多片区景区路网应成功提取");
        bool quadPoi[4] = {false, false, false, false};
        bool quadFac[4] = {false, false, false, false};
        for (int i = 0; i < pois.size(); ++i) {
            const auto& n = g.node(pois[i].nodeId);
            const double px = n.x / 2.0;
            const double py = -n.y / 2.0;
            const int q = (py >= 768.0 ? 2 : 0) + (px >= 1024.0 ? 1 : 0);
            if (pois[i].kind == ts::NodeKind::Facility) quadFac[q] = true;
            else quadPoi[q] = true;
        }
        check(quadPoi[0] && quadPoi[1] && quadPoi[2] && quadPoi[3],
              "大画幅景区的地标应均匀覆盖全部 4 个象限（含次级景区片区）");
        check(quadFac[0] && quadFac[1] && quadFac[2] && quadFac[3],
              "大画幅景区的服务设施应均匀覆盖全部 4 个象限（含次级景区片区）");
    }
}

// ---------------------------------------------------------------------------
// 100 个景区站点坐标映射（回归：此前 30..99 按 %30 回绕错配到其他城市）
// ---------------------------------------------------------------------------
void testAllScenicCoordinatesUnique() {
    using namespace travel::ui;
    auto checkSiteNear = [](int idx, double expectLat, double expectLon, const char* msg) {
        const ts::SiteInfo info = ts::Dataset::siteInfo(idx);
        const SiteGeo g = siteGeoFor(info);
        check(std::fabs(g.lat - expectLat) < 0.05 && std::fabs(g.lon - expectLon) < 0.05, msg);
    };
    checkSiteNear(0, 30.25, 120.14, "索引 0（西湖）应落在杭州");
    checkSiteNear(5, 33.16, 103.90, "索引 5（九寨沟）应落在诺日朗核心路网区");
    checkSiteNear(11, 34.49, 110.08, "索引 11（华山）应落在主峰步道区");
    check(siteGeoFor(ts::Dataset::siteInfo(1)).zoom >= 16, "黄山基准缩放应 >= 16 以加载步道");
    check(siteGeoFor(ts::Dataset::siteInfo(3)).zoom >= 16, "泰山基准缩放应 >= 16 以加载步道");
    check(siteGeoFor(ts::Dataset::siteInfo(5)).zoom >= 16, "九寨沟基准缩放应 >= 16 以加载步道");
    checkSiteNear(30, 31.24, 121.49, "索引 30（外滩）应落在上海而非回绕到西湖");
    checkSiteNear(38, 32.06, 118.85, "索引 38（中山陵）应落在南京而非回绕到长白山");
    checkSiteNear(46, 34.38, 109.28, "索引 46（兵马俑）应落在西安而非回绕到喀纳斯");
    checkSiteNear(50, 30.55, 114.30, "索引 50（黄鹤楼）应落在武汉而非回绕到周庄");
    checkSiteNear(85, 41.80, 123.46, "索引 85（沈阳故宫）应落在沈阳");
    checkSiteNear(99, 43.78, 87.62, "索引 99（国际大巴扎）应落在乌鲁木齐");
    // 山地/湖泊自然景区（含神农架及后续景区）应校准至有效路网核心区并扩展网格框选完整景区
    checkSiteNear(8, 42.04, 128.06, "索引 8（长白山）应落在天池北坡核心区");
    checkSiteNear(21, 27.74, 100.75, "索引 21（泸沽湖）应落在里格半岛湖岸区");
    checkSiteNear(22, 27.12, 100.25, "索引 22（玉龙雪山）应落在蓝月谷/甘海子核心区");
    checkSiteNear(24, 31.47, 110.40, "索引 24（神农架）应落在官门山/木鱼核心景区");
    checkSiteNear(25, 28.37, 121.07, "索引 25（雁荡山）应落在灵岩/灵峰核心景区");
    checkSiteNear(26, 43.89, 88.13, "索引 26（天山天池）应覆盖完整天池湖面与步道");
    checkSiteNear(27, 36.59, 100.47, "索引 27（青海湖）应落在二郎剑景区湖岸");
    check(siteGeoFor(ts::Dataset::siteInfo(24)).gridX >= 8 &&
              siteGeoFor(ts::Dataset::siteInfo(24)).gridY >= 6,
          "神农架应扩展瓦片网格至 8x6 以完整呈现山地景区");
    check(siteGeoFor(ts::Dataset::siteInfo(26)).gridX >= 10 &&
              siteGeoFor(ts::Dataset::siteInfo(26)).gridY >= 8,
          "天山天池应扩展瓦片网格至 10x8 以 100% 容纳天池湖面与环湖步道");
    check(siteGeoFor(ts::Dataset::siteInfo(27)).gridX >= 8 &&
              siteGeoFor(ts::Dataset::siteInfo(27)).gridY >= 6,
          "青海湖应扩展瓦片网格至 8x6 以完整呈现二郎剑半岛与湖面");
    check(siteGeoFor(ts::Dataset::siteInfo(0)).gridX >= 7 &&
              siteGeoFor(ts::Dataset::siteInfo(0)).gridY >= 5,
          "西湖应扩展至 7x5 以完整容纳湖面与周边景区");
    check(siteGeoFor(ts::Dataset::siteInfo(2)).gridX >= 8 &&
              siteGeoFor(ts::Dataset::siteInfo(2)).gridY >= 6,
          "颐和园应扩展至 8x6 以完整容纳万寿山与昆明湖");
    check(siteGeoFor(ts::Dataset::siteInfo(7)).zoom <= 16 &&
              siteGeoFor(ts::Dataset::siteInfo(7)).gridX >= 6 &&
              siteGeoFor(ts::Dataset::siteInfo(7)).gridY >= 5,
          "鼓浪屿应扩展至全岛海湾视野");
    check(siteGeoFor(ts::Dataset::siteInfo(8)).gridX >= 9 &&
              siteGeoFor(ts::Dataset::siteInfo(8)).gridY >= 8,
          "长白山应扩展至 9x8 以同时容纳完整天池湖面（含南缘）与北坡景区");
    check(siteGeoFor(ts::Dataset::siteInfo(21)).gridX >= 10 &&
              siteGeoFor(ts::Dataset::siteInfo(21)).gridY >= 8,
          "泸沽湖应扩展至 10x8 以容纳完整泸沽湖与环湖路");
    check(siteGeoFor(ts::Dataset::siteInfo(49)).zoom <= 15 &&
              siteGeoFor(ts::Dataset::siteInfo(49)).gridX >= 6 &&
              siteGeoFor(ts::Dataset::siteInfo(49)).gridY >= 5,
          "西安城墙应扩展至 z15 6x5 以容纳完整明城墙环线");
    check(siteGeoFor(ts::Dataset::siteInfo(51)).gridX >= 8 &&
              siteGeoFor(ts::Dataset::siteInfo(51)).gridY >= 6,
          "武汉东湖应扩展至 8x6 以容纳完整湖区与绿道");
    bool allGridsInRange = true;
    for (int i = 0; i < 100; ++i) {
        const SiteGeo g = siteGeoFor(ts::Dataset::siteInfo(i));
        if (g.gridX < 3 || g.gridX > 12 || g.gridY < 2 || g.gridY > 10 || g.zoom < 14 || g.zoom > 18) {
            allGridsInRange = false;
            break;
        }
    }
    check(allGridsInRange, "全部 100 个景区的网格尺寸与缩放层级均应在合法上限 [3..12]x[2..10] 内");
    check(siteGeoFor(ts::Dataset::siteInfo(1)).gridX >= 12 &&
              siteGeoFor(ts::Dataset::siteInfo(1)).gridY >= 10,
          "黄山应扩展至 12x10 以完整覆盖西海/北海/光明顶/迎客松/天都峰/云谷寺全核心景区");

    // 推荐/检索双击跳转预置园区匹配：青海湖/黄山/神农架/九寨沟/长白山/武夷山/漓江/天山天池必须精准命中
    // 已校准预置站点，同时跨城重名景点（北京故宫/瘦西湖/九华山/洛阳白云山/上海欢乐谷）绝不能误匹配
    check(matchPresetSiteIndex(QStringLiteral("青海湖"), QStringLiteral("青海"), 37.0, 100.0, false) == 27,
          "青海湖(目录湖心坐标 37.0,100.0)应匹配到已修正的预置站点 #27");
    check(matchPresetSiteIndex(QStringLiteral("黄山"), QStringLiteral("安徽"), 30.125, 118.1667, false) == 1,
          "黄山(省名仅安徽)应匹配到预置站点 #1");
    check(matchPresetSiteIndex(QStringLiteral("九寨沟风景名胜区"), QStringLiteral("四川"), 33.2, 103.9, false) == 5,
          "九寨沟风景名胜区应匹配到预置站点 #5");
    check(matchPresetSiteIndex(QStringLiteral("神农架林区"), QStringLiteral("湖北"), 31.7457, 110.6746, false) == 24,
          "神农架林区应匹配到预置站点 #24");
    check(matchPresetSiteIndex(QStringLiteral("长白山脉"), QString(), 41.733, 128.067, false) == 8,
          "长白山脉应匹配到预置站点 #8");
    check(matchPresetSiteIndex(QStringLiteral("武夷山"), QStringLiteral("福建"), 27.7167, 117.6833, false) == 13,
          "武夷山应匹配到预置站点 #13");
    check(matchPresetSiteIndex(QStringLiteral("漓江"), QString(), 24.6331, 110.6333, false) == 29,
          "漓江应匹配到预置站点 #29 桂林漓江");
    check(matchPresetSiteIndex(QStringLiteral("天池"), QString(), 43.8858, 88.1325, false) == 26,
          "新疆天池应匹配到预置站点 #26 天山天池");
    check(matchPresetSiteIndex(QStringLiteral("故宫"), QStringLiteral("北京"), 39.9158, 116.3908, false) == -1,
          "北京故宫绝不能误匹配到沈阳故宫");
    check(matchPresetSiteIndex(QStringLiteral("瘦西湖"), QStringLiteral("江苏 扬州"), 32.405, 119.423, false) == -1,
          "扬州瘦西湖绝不能误匹配到杭州西湖");
    check(matchPresetSiteIndex(QStringLiteral("九华山"), QStringLiteral("安徽"), 30.483, 117.8, false) == -1,
          "安徽九华山绝不能误匹配到陕西华山");
    check(matchPresetSiteIndex(QStringLiteral("上海欢乐谷"), QStringLiteral("上海"), 31.095, 121.213, false) == -1,
          "上海欢乐谷绝不能误匹配到深圳欢乐谷");
}

// ---------------------------------------------------------------------------
// 真实高德 2D 平面图区块提取与矢量渲染校验（拒绝随机生成，校验真实像素地理对齐）
// ---------------------------------------------------------------------------
void testAmap2DLanduseAndWaterGeneration() {
    using namespace travel::ui;
    ts::DirectedGraph g;
    ts::ArrayList<ts::PoiInfo> pois;
    ts::Dataset::buildSite(0, &g, &pois);

    QRectF world(0.0, 0.0, 512.0, 512.0);
    TileSource src;
    src.setDiskCacheDir(QString());
    src.setGraph(&g, world, 42);

    // 1. 未提供真实地图时，绝不能随机捏造湖泊或绿地
    {
        const VectorTile rawTile = src.buildTile(13, 0, 0);
        bool hasFakeWater = false;
        bool hasFakeGreen = false;
        for (const TileFeature& f : rawTile.features) {
            if (f.layer == TileLayerId::Water) hasFakeWater = true;
            if (f.layer == TileLayerId::Boundary) hasFakeGreen = true;
        }
        check(!hasFakeWater, "未注入真实底图时不应随机生成假湖泊");
        check(!hasFakeGreen, "未注入真实底图时不应随机生成假绿地");
    }

    // 2. 用实测高德 2D 平面图调色板绘制一张包含大学校园与景区的测试图，验证真实位置与轮廓提取
    QImage sample(512, 512, QImage::Format_ARGB32);
    sample.fill(QColor(252, 249, 242));  // 高德普通底色
    {
        QPainter p(&sample);
        p.setPen(Qt::NoPen);
        // 大学校园教育用地底色 RGB(220, 234, 240)（绝不能被误判为湖泊！）
        p.setBrush(QColor(220, 234, 240));
        p.drawRect(QRect(20, 200, 460, 280));
        // 大学教学楼浅蓝灰 RGB(221, 234, 249)
        p.setBrush(QColor(221, 234, 249));
        p.drawRect(QRect(60, 260, 110, 70));
        // 大学塑胶跑道 RGB(233, 194, 190) + 绿茵足球场 RGB(164, 223, 185)
        p.setBrush(QColor(233, 194, 190));
        p.drawRoundedRect(QRect(280, 250, 140, 100), 28, 28);
        p.setBrush(QColor(164, 223, 185));
        p.drawRect(QRect(310, 275, 80, 50));
        // 左上角真实湖泊 RGB(173, 210, 255)
        p.setBrush(QColor(173, 210, 255));
        p.drawEllipse(QRect(40, 40, 140, 100));
        // 右上角真实公园绿地 RGB(207, 232, 167)
        p.setBrush(QColor(207, 232, 167));
        p.drawRoundedRect(QRect(280, 50, 160, 120), 16, 16);
        // 常规市区建筑楼房 RGB(238, 236, 231)
        p.setBrush(QColor(238, 236, 231));
        p.drawRect(QRect(190, 60, 70, 60));
    }

    const QVector<ExtractedLandusePolygon> extracted =
        MapLanduseExtractor::extractFromAmap2D(sample, 1.0, QPointF(0.0, 0.0));

    bool foundWaterAtRealPos = false;
    bool waterLeakedToCampus = false;
    bool foundCampusPlaza = false;
    bool foundCampusBuilding = false;
    bool foundSportsTrack = false;
    bool foundGreenAtRealPos = false;
    bool foundCityBldgAtRealPos = false;
    for (const ExtractedLandusePolygon& poly : extracted) {
        const QPointF c = poly.bounds.center();
        if (poly.kind == LanduseKind::Water) {
            if (c.x() >= 60 && c.x() <= 160 && c.y() >= 50 && c.y() <= 130) {
                foundWaterAtRealPos = true;
            } else if (c.y() > 190) {
                waterLeakedToCampus = true;
            }
        }
        if (poly.kind == LanduseKind::CampusPlaza && c.y() >= 200) {
            foundCampusPlaza = true;
        }
        if (poly.kind == LanduseKind::Sports && c.x() >= 280 && c.y() >= 250) {
            foundSportsTrack = true;
        }
        if (poly.kind == LanduseKind::Green && c.x() >= 300 && c.x() <= 420 && c.y() >= 70 && c.y() <= 150) {
            foundGreenAtRealPos = true;
        }
        if (poly.kind == LanduseKind::Building && c.x() >= 70 && c.x() <= 160 && c.y() >= 265 && c.y() <= 325) {
            foundCampusBuilding = true;
        }
        if (poly.kind == LanduseKind::Building && c.x() >= 195 && c.x() <= 255 && c.y() >= 65 && c.y() <= 115) {
            foundCityBldgAtRealPos = true;
        }
    }
    check(foundWaterAtRealPos, "应从高德 2D 像素精确提取真实位置的湖泊轮廓");
    check(!waterLeakedToCampus, "大学校园底色 RGB(220,234,240) 绝不能被误判为湖泊");
    check(foundCampusPlaza, "应正确识别大学校园教育用地底色为 CampusPlaza");
    check(foundCampusBuilding, "应正确识别大学教学楼浅蓝灰 RGB(221,234,249) 为 Building");
    check(foundSportsTrack, "应正确识别大学塑胶跑道 RGB(233,194,190) 为 Sports");
    check(foundGreenAtRealPos, "应从高德 2D 像素精确提取真实位置的绿地轮廓");
    check(foundCityBldgAtRealPos, "应从高德 2D 像素精确提取常规市区建筑轮廓");

    // 3. 注入 TileSource 并校验多图层渲染栈平衡
    src.setRealLanduse(extracted, 42);
    const VectorTile rootTile = src.buildTile(13, 0, 0);
    bool tileHasWater = false;
    bool tileHasGreen = false;
    bool tileHasBldg = false;
    for (const TileFeature& f : rootTile.features) {
        if (f.layer == TileLayerId::Water) tileHasWater = true;
        if (f.layer == TileLayerId::Boundary) tileHasGreen = true;
        if (f.layer == TileLayerId::Buildings) tileHasBldg = true;
    }
    check(tileHasWater && tileHasGreen && tileHasBldg, "注入真实区块后矢量瓦片应包含水体、绿地和建筑层");

    QImage img(256, 256, QImage::Format_ARGB32);
    img.fill(Qt::white);
    QPainter painter(&img);
    const QTransform before = painter.worldTransform();
    MapRenderer renderer;
    renderer.setStyle(MapStyle::forZoom(15));
    renderer.setViewScale(1.0);
    renderer.beginFrame();
    QTransform t;
    t.scale(256.0 / VectorTile::kExtent, 256.0 / VectorTile::kExtent);
    renderer.drawLayer(&painter, TileLayerId::Boundary, rootTile, t);
    renderer.drawLayer(&painter, TileLayerId::Water, rootTile, t);
    renderer.drawLayer(&painter, TileLayerId::Buildings, rootTile, t);
    renderer.drawLayer(&painter, TileLayerId::Roads, rootTile, t);
    renderer.endFrame();
    check(painter.worldTransform() == before, "真实多区块图层渲染后 QPainter 变换栈应保持平衡");

    // 4. 校验同步地点的严格景区范围裁剪与 VectorTile (TSVT v1) 矢量存储往返一致
    {
        ts::DirectedGraph cg;
        const int n0 = cg.addNode("西湖正门", 100.0, -100.0, ts::NodeKind::Attraction);
        const int n1 = cg.addNode("断桥残雪", 260.0, -240.0, ts::NodeKind::Attraction);
        const int n2 = cg.addNode("湖畔洗手间", 180.0, -170.0, ts::NodeKind::Facility);
        cg.addEdge(n0, n2, 100.0, 1.5, ts::kModeWalk, 0.9, 0.8, true);
        cg.addEdge(n2, n1, 100.0, 1.5, ts::kModeWalk, 0.9, 0.8, true);

        TileSource clipSrc;
        clipSrc.setDiskCacheDir(QString());
        clipSrc.setGraph(&cg, QRectF(0.0, 0.0, 500.0, 500.0), 77);
        QVector<SyncedMapPlace> synced;
        // 景区内部紧邻路网的真实地点（应保留并存入 VectorTile）
        synced.append(SyncedMapPlace{QPointF(190.0, 175.0), QStringLiteral("平湖秋月"),
                                     QStringLiteral("景点"), static_cast<int>(MapIconCode::Attraction), 1});
        // 景区范围之外的散落地点（必须被严格裁剪掉）
        synced.append(SyncedMapPlace{QPointF(420.0, 420.0), QStringLiteral("景区外围商场"),
                                     QStringLiteral("商店"), static_cast<int>(MapIconCode::Shop), 1});
        clipSrc.setSyncedPlaces(synced);

        const VectorTile vt = clipSrc.buildTile(13, 0, 0);
        const QByteArray raw = vt.serialize();
        VectorTile parsed;
        QString err;
        check(VectorTile::parse(raw, &parsed, &err), "含同步矢量图标与文字的 VectorTile 应正常往返序列化");

        bool hasInsideSynced = false;
        bool hasOutsideSynced = false;
        bool hasFacilityIcon = false;
        for (const TileFeature& f : parsed.features) {
            if (f.layer != TileLayerId::Labels) continue;
            const QString nm = f.props.value(QStringLiteral("name")).toString();
            const int icon = f.props.value(QStringLiteral("icon"), 0).toInt();
            if (nm == QStringLiteral("平湖秋月") && icon == static_cast<int>(MapIconCode::Attraction)) {
                hasInsideSynced = true;
            }
            if (nm == QStringLiteral("景区外围商场")) {
                hasOutsideSynced = true;
            }
            if (nm == QStringLiteral("湖畔洗手间") && icon == static_cast<int>(MapIconCode::Restroom)) {
                hasFacilityIcon = true;
            }
        }
        check(hasInsideSynced, "景区范围内的同步地点应带矢量图标编码存入 VectorTile");
        check(!hasOutsideSynced, "景区范围之外的同步地点必须被严格裁剪掉，不得写入 VectorTile");
        check(hasFacilityIcon, "设施节点应自动编码为对应矢量图标并存入 VectorTile");
    }
}

}  // namespace

int main() {
    std::printf("=== 矢量瓦片单元测试 ===\n");

    testEmptyTileRoundTrip();
    testSampleTileRoundTrip();
    testInvalidInput();
    testChooseTileZoom();
    testMapStyleMonotonic();
    testRasterZoomClamp();
    testPlaceholderDetection();
    testTileSourceGraphKeyInvalidation();
    testPolylineSmoothing();
    testStitchLocalToScene();
    testRendererPainterStackBalance();
    testTileSourceLongEdgeCrossing();
    testRoadExtractorImprovements();
    testAllScenicCoordinatesUnique();
    testAmap2DLanduseAndWaterGeneration();

    std::printf("=== 汇总：通过 %d 项，失败 %d 项 ===\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
