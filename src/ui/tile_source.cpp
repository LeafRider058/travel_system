// src/ui/tile_source.cpp
// 矢量瓦片数据源实现：内存 LRU -> 磁盘缓存 -> 由路网图即时生成。
#include "tile_source.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <cmath>

namespace travel::ui {
namespace {

constexpr double kEps = 1e-9;

// 离线无真实地图底图时，仅按图节点实际位置提供保守的建筑占位轮廓
double buildingHalfSize(ts::NodeKind kind) {
    switch (kind) {
        case ts::NodeKind::Library: return 20.0;
        case ts::NodeKind::Teaching: return 18.0;
        case ts::NodeKind::Dormitory: return 13.0;
        case ts::NodeKind::Office: return 16.0;
        case ts::NodeKind::Attraction: return 17.0;
        default: return 11.0;
    }
}

int labelRank(ts::NodeKind kind) {
    switch (kind) {
        case ts::NodeKind::Library: return 1;
        case ts::NodeKind::Attraction: return 1;
        case ts::NodeKind::Teaching: return 2;
        case ts::NodeKind::Office: return 3;
        case ts::NodeKind::Dormitory: return 4;
        default: return 5;
    }
}

}  // namespace

int classifyMapIconCode(ts::NodeKind kind, const QString& name, const QString& rawCategory) {
    if (kind != ts::NodeKind::Facility) {
        switch (kind) {
            case ts::NodeKind::Attraction: return static_cast<int>(MapIconCode::Attraction);
            case ts::NodeKind::Teaching: return static_cast<int>(MapIconCode::Teaching);
            case ts::NodeKind::Library: return static_cast<int>(MapIconCode::Library);
            case ts::NodeKind::Office:
            case ts::NodeKind::Dormitory: return static_cast<int>(MapIconCode::Building);
            default: return static_cast<int>(MapIconCode::None);
        }
    }
    const QString text = rawCategory + QStringLiteral(" ") + name;
    if (text.contains(QStringLiteral("洗手间")) || text.contains(QStringLiteral("卫生间")) ||
        text.contains(QStringLiteral("厕所"))) {
        return static_cast<int>(MapIconCode::Restroom);
    }
    if (text.contains(QStringLiteral("食堂")) || text.contains(QStringLiteral("餐厅")) ||
        text.contains(QStringLiteral("饭店")) || text.contains(QStringLiteral("面馆")) ||
        text.contains(QStringLiteral("小吃")) || text.contains(QStringLiteral("素食")) ||
        text.contains(QStringLiteral("素斋")) || text.contains(QStringLiteral("烧烤")) ||
        text.contains(QStringLiteral("快餐")) || text.contains(QStringLiteral("夜宵"))) {
        return static_cast<int>(MapIconCode::Dining);
    }
    if (text.contains(QStringLiteral("咖啡")) || text.contains(QStringLiteral("茶室")) ||
        text.contains(QStringLiteral("茶饮")) || text.contains(QStringLiteral("烘焙"))) {
        return static_cast<int>(MapIconCode::Cafe);
    }
    if (text.contains(QStringLiteral("停车")) || text.contains(QStringLiteral("车库")) ||
        text.contains(QStringLiteral("车棚"))) {
        return static_cast<int>(MapIconCode::Parking);
    }
    if (text.contains(QStringLiteral("医务")) || text.contains(QStringLiteral("医疗")) ||
        text.contains(QStringLiteral("医院")) || text.contains(QStringLiteral("急救")) ||
        text.contains(QStringLiteral("药房")) || text.contains(QStringLiteral("健康")) ||
        text.contains(QStringLiteral("母婴"))) {
        return static_cast<int>(MapIconCode::Medical);
    }
    if (text.contains(QStringLiteral("超市")) || text.contains(QStringLiteral("便利店")) ||
        text.contains(QStringLiteral("商店")) || text.contains(QStringLiteral("文创")) ||
        text.contains(QStringLiteral("纪念品")) || text.contains(QStringLiteral("特产")) ||
        text.contains(QStringLiteral("山货")) || text.contains(QStringLiteral("补给")) ||
        text.contains(QStringLiteral("售货")) || text.contains(QStringLiteral("报刊")) ||
        text.contains(QStringLiteral("minimart")) || text.contains(QStringLiteral("商亭"))) {
        return static_cast<int>(MapIconCode::Shop);
    }
    if (text.contains(QStringLiteral("图书")) || text.contains(QStringLiteral("阅览")) ||
        text.contains(QStringLiteral("书屋")) || text.contains(QStringLiteral("书吧")) ||
        text.contains(QStringLiteral("自习")) || text.contains(QStringLiteral("文献")) ||
        text.contains(QStringLiteral("期刊")) || text.contains(QStringLiteral("导览厅"))) {
        return static_cast<int>(MapIconCode::ReadingRoom);
    }
    if (text.contains(QStringLiteral("快递")) || text.contains(QStringLiteral("驿站")) ||
        text.contains(QStringLiteral("寄存")) || text.contains(QStringLiteral("邮政")) ||
        text.contains(QStringLiteral("储物")) || text.contains(QStringLiteral("包裹")) ||
        text.contains(QStringLiteral("失物"))) {
        return static_cast<int>(MapIconCode::Courier);
    }
    if (text.contains(QStringLiteral("观光车")) || text.contains(QStringLiteral("车站")) ||
        text.contains(QStringLiteral("索道")) || text.contains(QStringLiteral("码头"))) {
        return static_cast<int>(MapIconCode::Transit);
    }
    return static_cast<int>(MapIconCode::FacilityOther);
}

int tileCountForZoom(int zoom) {
    const int clamped = std::clamp(zoom, kVectorZoomMin, kVectorZoomMax);
    return 1 << (clamped - kVectorZoomMin);
}

int chooseTileZoom(const QRectF& worldRect, double viewScale) {
    if (worldRect.isEmpty() || viewScale <= kEps) return kVectorZoomMin;
    // 目标：整幅世界矩形在当前缩放下铺满约 256px * 2^n
    const double screenW = worldRect.width() * viewScale;
    const double tilesWant = screenW / 256.0;
    int level = kVectorZoomMin;
    if (tilesWant > 1.0) {
        level = kVectorZoomMin + static_cast<int>(std::floor(std::log2(tilesWant)));
    }
    return std::clamp(level, kVectorZoomMin, kVectorZoomMax);
}

TileSource::TileSource() = default;

void TileSource::setGraph(const ts::DirectedGraph* graph, const QRectF& worldRect, int graphKey) {
    // graphKey 变化同样必须让缓存失效：站点切换时图对象地址不变，但节点、
    // 边、拥堵数据全变了，继续用旧瓦片会把上一个站点的道路画到当前景点上。
    if (graph_ != graph || worldRect_ != worldRect || graphKey_ != graphKey) {
        memory_.clear();
        lru_.clear();
    }
    graph_ = graph;
    worldRect_ = worldRect;
    graphKey_ = graphKey;
}

void TileSource::setRealLanduse(QVector<ExtractedLandusePolygon> polygons, int landuseKey) {
    realLanduse_ = std::move(polygons);
    landuseKey_ = landuseKey;
    memory_.clear();
    lru_.clear();
}

void TileSource::clearRealLanduse() {
    if (realLanduse_.isEmpty() && landuseKey_ == -1) return;
    realLanduse_.clear();
    landuseKey_ = -1;
    memory_.clear();
    lru_.clear();
}

void TileSource::setNodeCategories(QHash<int, QString> categories) {
    nodeCategories_ = std::move(categories);
    memory_.clear();
    lru_.clear();
}

void TileSource::setSyncedPlaces(QVector<SyncedMapPlace> places) {
    syncedPlaces_ = std::move(places);
    memory_.clear();
    lru_.clear();
}

void TileSource::clearSyncedPlaces() {
    if (syncedPlaces_.isEmpty()) return;
    syncedPlaces_.clear();
    memory_.clear();
    lru_.clear();
}

void TileSource::clear() {
    graph_ = nullptr;
    worldRect_ = QRectF();
    graphKey_ = -1;
    realLanduse_.clear();
    landuseKey_ = -1;
    nodeCategories_.clear();
    syncedPlaces_.clear();
    memory_.clear();
    lru_.clear();
}

QString TileSource::cacheFileName(const QString& layerKey, int z, int x, int y) {
    return QStringLiteral("%1_%2_%3_%4.tsvt").arg(layerKey).arg(z).arg(x).arg(y);
}

QRectF TileSource::tileRect(int zoom, int tx, int ty) const {
    if (worldRect_.isEmpty()) return QRectF();
    const int count = tileCountForZoom(zoom);
    const double tw = worldRect_.width() / count;
    const double th = worldRect_.height() / count;
    return QRectF(worldRect_.left() + tx * tw, worldRect_.top() + ty * th, tw, th);
}

void TileSource::touch(const QString& key) {
    lru_.remove(key);
    lru_.push_front(key);
    while (static_cast<int>(lru_.size()) > kMaxMemoryTiles) {
        const QString victim = lru_.back();
        lru_.pop_back();
        memory_.remove(victim);
    }
}

bool TileSource::tile(int zoom, int tx, int ty, VectorTile* out, bool* fromDisk, bool* fromMemory) {
    if (out == nullptr) return false;
    if (fromDisk != nullptr) *fromDisk = false;
    if (fromMemory != nullptr) *fromMemory = false;

    const int count = tileCountForZoom(zoom);
    if (tx < 0 || ty < 0 || tx >= count || ty >= count) {
        out->clear();
        return false;
    }

    const QString key = QStringLiteral("%1_%2_%3").arg(zoom).arg(tx).arg(ty);
    auto hit = memory_.find(key);
    if (hit != memory_.end()) {
        *out = hit.value();
        touch(key);
        if (fromMemory != nullptr) *fromMemory = true;
        return true;
    }

    // 磁盘缓存
    if (!diskDir_.isEmpty()) {
        const QString path = QDir(diskDir_).filePath(cacheFileName(QStringLiteral("v"), zoom, tx, ty));
        QFile file(path);
        if (file.exists() && file.open(QIODevice::ReadOnly)) {
            const QByteArray raw = file.readAll();
            file.close();
            QString err;
            if (VectorTile::parse(raw, out, &err) && out->z == zoom) {
                memory_.insert(key, *out);
                touch(key);
                if (fromDisk != nullptr) *fromDisk = true;
                return true;
            }
        }
    }

    // 即时生成
    *out = buildTile(zoom, tx, ty);
    memory_.insert(key, *out);
    touch(key);
    return true;
}

VectorTile TileSource::buildTile(int zoom, int tx, int ty) const {
    VectorTile tile;
    tile.z = zoom;
    tile.x = tx;
    tile.y = ty;
    tile.extent = VectorTile::kExtent;

    const QRectF rect = tileRect(zoom, tx, ty);
    if (rect.isEmpty() || graph_ == nullptr) return tile;

    const double scaleX = tile.extent / rect.width();
    const double scaleY = tile.extent / rect.height();
    auto toLocal = [&rect, scaleX, scaleY](double sx, double sy) {
        return QPointF((sx - rect.left()) * scaleX, (sy - rect.top()) * scaleY);
    };
    // 要素是否与瓦片相交（留 2% 余量，避免边线上漏画）
    const QRectF padded = rect.adjusted(-rect.width() * 0.02, -rect.height() * 0.02,
                                        rect.width() * 0.02, rect.height() * 0.02);
    auto inside = [&padded](double sx, double sy) { return padded.contains(QPointF(sx, sy)); };

    const ts::DirectedGraph& g = *graph_;

    // ---- 真实地理区块（从真实高德 2D 平面图提取的湖泊、绿地、校园/广场、建筑轮廓） ----
    // 完全遵循真实地理分布，绝不随机生成虚构的湖泊或绿地。
    if (!realLanduse_.isEmpty()) {
        for (const ExtractedLandusePolygon& poly : realLanduse_) {
            if (poly.worldPoints.size() < 3) continue;
            if (!padded.intersects(poly.bounds)) continue;
            TileFeature f;
            f.geom = TileGeomType::Polygon;
            f.points.reserve(poly.worldPoints.size());
            for (const QPointF& wp : poly.worldPoints) {
                f.points.append(toLocal(wp.x(), wp.y()));
            }
            switch (poly.kind) {
                case LanduseKind::Water:
                    f.layer = TileLayerId::Water;
                    f.props.insert(QStringLiteral("kind"), QStringLiteral("lake"));
                    break;
                case LanduseKind::Green:
                    f.layer = TileLayerId::Boundary;
                    f.props.insert(QStringLiteral("kind"),
                                   poly.areaPx >= 180.0 ? QStringLiteral("park") : QStringLiteral("green"));
                    break;
                case LanduseKind::CampusPlaza:
                    f.layer = TileLayerId::Boundary;
                    f.props.insert(QStringLiteral("kind"), QStringLiteral("plaza"));
                    break;
                case LanduseKind::Sports:
                    f.layer = TileLayerId::Boundary;
                    f.props.insert(QStringLiteral("kind"), QStringLiteral("sports"));
                    break;
                case LanduseKind::Building:
                    f.layer = TileLayerId::Buildings;
                    // 按真实建筑面积区分主地标楼（bkind=2）、标准楼（bkind=1）、小型建筑（bkind=0）
                    f.props.insert(QStringLiteral("bkind"),
                                   poly.areaPx >= 90.0 ? 2 : (poly.areaPx >= 24.0 ? 1 : 0));
                    break;
            }
            tile.features.append(std::move(f));
        }
    }

    // ---- 道路 ----
    for (int e = 0; e < g.edgeCount(); ++e) {
        const auto& edge = g.edge(e);
        const auto& a = g.node(edge.u);
        const auto& b = g.node(edge.v);
        // 场景坐标：mapPoint(x, y) = (x, -y)
        const double ax = a.x;
        const double ay = -a.y;
        const double bx = b.x;
        const double by = -b.y;
        const bool main = edge.isMajorRoad();
        // 景区/校园矢量底图在任意缩放层级都完整保留主干道、次干道与步道，
        // 避免全览视角（z13/z14）下平面图与纯路网丢失山间步道/岸边支路，与卫星图保持 100% 一致。
        // 只要路段包围盒与瓦片相交就保留：高缩放下瓦片很小，长路段两端点
        // 可能都在瓦片外但线段穿过瓦片，仅判端点会导致缩放后道路断裂。
        const QRectF segBox(std::min(ax, bx) - 1e-6, std::min(ay, by) - 1e-6,
                            std::fabs(bx - ax) + 2e-6, std::fabs(by - ay) + 2e-6);
        if (!padded.intersects(segBox)) continue;

        TileFeature f;
        f.layer = TileLayerId::Roads;
        f.geom = TileGeomType::LineString;
        f.points.append(toLocal(ax, ay));
        f.points.append(toLocal(bx, by));
        f.props.insert(QStringLiteral("cls"), main ? 1 : 0);
        f.props.insert(QStringLiteral("rcls"), static_cast<int>(edge.roadClass));
        f.props.insert(QStringLiteral("eid"), e);
        tile.features.append(f);
    }

    // ---- 离线兜底建筑（仅在尚未拿到真实高德 2D 提取结果时，按节点真实位置绘制保守轮廓） ----
    if (realLanduse_.isEmpty() && zoom >= 15) {
        for (int i = 0; i < g.nodeCount(); ++i) {
            const auto& n = g.node(i);
            const bool isBuilding = (n.kind == ts::NodeKind::Teaching || n.kind == ts::NodeKind::Dormitory ||
                                     n.kind == ts::NodeKind::Office || n.kind == ts::NodeKind::Library ||
                                     n.kind == ts::NodeKind::Attraction);
            if (!isBuilding) continue;
            const double cx = n.x;
            const double cy = -n.y;
            if (!inside(cx, cy)) continue;
            const double h = buildingHalfSize(n.kind);
            TileFeature f;
            f.layer = TileLayerId::Buildings;
            f.geom = TileGeomType::Polygon;
            f.points.append(toLocal(cx - h, cy - h));
            f.points.append(toLocal(cx + h, cy - h));
            f.points.append(toLocal(cx + h, cy + h));
            f.points.append(toLocal(cx - h, cy + h));
            f.props.insert(QStringLiteral("name"), QString::fromStdString(n.name));
            f.props.insert(QStringLiteral("bkind"), 1);
            tile.features.append(f);
        }
    }

    // ---- 矢量地点图标与文字注记（统一存储在 VectorTile::Labels 层，支持 TSVT v1 编解码） ----
    // 1) 计算景区/校园真实路网紧凑边界（不外扩），用于严格裁剪外部同步地点，杜绝范围外散落
    QRectF strictSiteBounds;
    bool hasStrictBounds = false;
    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        const QPointF p(n.x, -n.y);
        if (!hasStrictBounds) {
            strictSiteBounds = QRectF(p, QSizeF(0.0, 0.0));
            hasStrictBounds = true;
        } else {
            const double l = std::min(strictSiteBounds.left(), p.x());
            const double t = std::min(strictSiteBounds.top(), p.y());
            const double r = std::max(strictSiteBounds.right(), p.x());
            const double b = std::max(strictSiteBounds.bottom(), p.y());
            strictSiteBounds = QRectF(l, t, r - l, b - t);
        }
    }

    QHash<QString, bool> emittedNames;
    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        if (n.kind == ts::NodeKind::Intersection) continue;
        const double cx = n.x;
        const double cy = -n.y;
        if (!inside(cx, cy)) continue;
        const QString name = QString::fromStdString(n.name);
        const QString cat = nodeCategories_.value(i);
        const int icon = classifyMapIconCode(n.kind, name, cat);

        TileFeature f;
        f.layer = TileLayerId::Labels;
        f.geom = TileGeomType::Point;
        f.points.append(toLocal(cx, cy));
        f.props.insert(QStringLiteral("name"), name);
        f.props.insert(QStringLiteral("rank"), labelRank(n.kind));
        f.props.insert(QStringLiteral("icon"), icon);
        f.props.insert(QStringLiteral("nid"), i);
        if (!cat.isEmpty()) f.props.insert(QStringLiteral("cat"), cat);
        tile.features.append(std::move(f));
        emittedNames.insert(name, true);
    }

    // 2) 同步映射的真实外部地点：严格裁剪在景区/校园真实紧凑边界内，且必须靠近真实路网节点（<= 95m）
    if (!syncedPlaces_.isEmpty() && hasStrictBounds) {
        constexpr double kMaxDistToRoadMeters = 95.0;
        const double maxDistSq = kMaxDistToRoadMeters * kMaxDistToRoadMeters;
        for (const SyncedMapPlace& sp : syncedPlaces_) {
            if (sp.name.isEmpty() || emittedNames.contains(sp.name)) continue;
            if (!strictSiteBounds.contains(sp.scenePos)) continue;
            if (!inside(sp.scenePos.x(), sp.scenePos.y())) continue;

            // 二次空间过滤：排除紧凑矩形四角空白处的非景区地点，要求紧邻真实景区/校园路网
            bool nearRoad = false;
            for (int i = 0; i < g.nodeCount(); ++i) {
                const auto& n = g.node(i);
                const double dx = sp.scenePos.x() - n.x;
                const double dy = sp.scenePos.y() - (-n.y);
                if (dx * dx + dy * dy <= maxDistSq) {
                    nearRoad = true;
                    break;
                }
            }
            if (!nearRoad) continue;

            TileFeature f;
            f.layer = TileLayerId::Labels;
            f.geom = TileGeomType::Point;
            f.points.append(toLocal(sp.scenePos.x(), sp.scenePos.y()));
            f.props.insert(QStringLiteral("name"), sp.name);
            f.props.insert(QStringLiteral("rank"), sp.rank);
            f.props.insert(QStringLiteral("icon"), sp.iconCode);
            f.props.insert(QStringLiteral("synced"), 1);
            if (!sp.category.isEmpty()) f.props.insert(QStringLiteral("cat"), sp.category);
            tile.features.append(std::move(f));
            emittedNames.insert(sp.name, true);
        }
    }

    return tile;
}

}  // namespace travel::ui
