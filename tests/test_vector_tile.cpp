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
#include <QString>

#include "map_quality.h"
#include "map_style.h"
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

    std::printf("=== 汇总：通过 %d 项，失败 %d 项 ===\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
