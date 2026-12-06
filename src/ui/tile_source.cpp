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

// 建筑轮廓边长（米）：建筑在图中是点要素，这里按类型给一个方形占位轮廓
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

void TileSource::clear() {
    graph_ = nullptr;
    worldRect_ = QRectF();
    graphKey_ = -1;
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

    const bool detailed = (zoom >= 15);
    const ts::DirectedGraph& g = *graph_;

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
        const bool main = (edge.mask & ts::kModeShuttle) != 0;
        if (!detailed && !main) continue;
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
        f.props.insert(QStringLiteral("eid"), e);
        tile.features.append(f);
    }

    // ---- 建筑 ----
    if (zoom >= 15) {
        for (int i = 0; i < g.nodeCount(); ++i) {
            const auto& n = g.node(i);
            const bool isBuilding = (n.kind == ts::NodeKind::Teaching || n.kind == ts::NodeKind::Dormitory ||
                                     n.kind == ts::NodeKind::Office || n.kind == ts::NodeKind::Library ||
                                     n.kind == ts::NodeKind::Attraction);
            if (!isBuilding) continue;
            const double cx = n.x;
            const double cy = -n.y;
            if (!inside(cx, cy)) continue;
            // 建筑半边长（场景单位）。节点间距 92，主干道宽约 6，取 26~34 才能
            // 在 z15+ 的视野里形成清晰的街区感，同时不吞掉道路。
            const double h = buildingHalfSize(n.kind);
            TileFeature f;
            f.layer = TileLayerId::Buildings;
            f.geom = TileGeomType::Polygon;
            f.points.append(toLocal(cx - h, cy - h));
            f.points.append(toLocal(cx + h, cy - h));
            f.points.append(toLocal(cx + h, cy + h));
            f.points.append(toLocal(cx - h, cy + h));
            f.props.insert(QStringLiteral("name"), QString::fromStdString(n.name));
            tile.features.append(f);
        }
    }

    // ---- 注记 ----
    for (int i = 0; i < g.nodeCount(); ++i) {
        const auto& n = g.node(i);
        if (n.kind == ts::NodeKind::Intersection) continue;
        if (n.kind == ts::NodeKind::Facility && zoom < 16) continue;
        const double cx = n.x;
        const double cy = -n.y;
        if (!inside(cx, cy)) continue;
        TileFeature f;
        f.layer = TileLayerId::Labels;
        f.geom = TileGeomType::Point;
        f.points.append(toLocal(cx, cy));
        f.props.insert(QStringLiteral("name"), QString::fromStdString(n.name));
        f.props.insert(QStringLiteral("rank"), labelRank(n.kind));
        f.props.insert(QStringLiteral("nid"), i);
        tile.features.append(f);
    }

    return tile;
}

}  // namespace travel::ui
