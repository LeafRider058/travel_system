// src/ui/tile_source.h
// 矢量瓦片数据源：负责「按层级 + 瓦片编号」取到一份 VectorTile。
//
// 功能：
//   1. 从本地磁盘缓存读取（cache/tiles_v/{layer}_{z}_{x}_{y}.tsvt）；
//   2. 缓存缺失时，由当前站点的路网图（DirectedGraph）**即时生成**该瓦片的矢量要素；
//   3. 进程内做 LRU 缓存，避免反复解析。
// 时间复杂度：命中内存 O(1)；命中磁盘 O(瓦片字节数)；生成 O(该瓦片内要素数)。
// 空间复杂度：内存 LRU 上限 kMaxMemoryTiles 张瓦片。
// 边界条件：
//   - 图为空 / 站点未设置时返回空瓦片（features 为空），调用方应据此降级；
//   - 瓦片编号越界时返回空瓦片；
//   - 磁盘文件损坏时丢弃并回退到即时生成。
#pragma once

#include <QHash>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <list>

#include "common/types.h"
#include "ds/directed_graph.h"
#include "map_landuse_extractor.h"
#include "vector_tile.h"

namespace travel::ui {

// 瓦片金字塔的层级范围，与 MapStyle / 视图缩放推导共用同一组常量
constexpr int kVectorZoomMin = 13;
constexpr int kVectorZoomMax = 18;

// 矢量瓦片内统一的图标编码（存入 TileFeature::props["icon"]，支持 TSVT v1 序列化）
enum class MapIconCode : int {
    None = 0,
    Attraction = 1,
    Teaching = 2,
    Library = 3,
    Building = 4,
    // 基础设施图标（>= 10）
    Restroom = 10,
    Dining = 11,
    Cafe = 12,
    Shop = 13,
    Parking = 14,
    Medical = 15,
    ReadingRoom = 16,
    Courier = 17,
    Transit = 18,
    FacilityOther = 19
};

// 同步映射到平面图/路网图的真实外部地点（经纬度投影到场景坐标后，按景区范围严格裁剪并写入 VectorTile）
struct SyncedMapPlace {
    QPointF scenePos;
    QString name;
    QString category;
    int iconCode = static_cast<int>(MapIconCode::Attraction);
    int rank = 2;
};

// 根据节点名称与分类推导统一的矢量图标编码
int classifyMapIconCode(ts::NodeKind kind, const QString& name, const QString& rawCategory = QString());

// 层级 L 对应的瓦片行/列数（L=13 -> 1x1，L=18 -> 32x32）
int tileCountForZoom(int zoom);

// 由「场景矩形 + 当前视图缩放(gain)」推导最合适的瓦片层级：
// 目标是一张瓦片在屏幕上约等于 256 像素。
int chooseTileZoom(const QRectF& worldRect, double viewScale);

class TileSource {
public:
    TileSource();

    // 设定本数据源服务的范围与几何来源。
    // graphKey 用于区分「同一张图对象、内容却已被重建」的情况：RouteService
    // 的图是成员对象，切换站点就地重建后指针不变，仅靠 graph 指针无法发现
    // 内容已换，缓存就会把上一个站点的瓦片继续喂给新站点。调用方传入
    // 「站点号 / 自定义定位序号」这类内容标识即可。
    void setGraph(const ts::DirectedGraph* graph, const QRectF& worldRect, int graphKey);
    // 注入从真实高德 2D 平面图提取的地理区块（湖泊、绿地、广场、真实建筑轮廓）
    void setRealLanduse(QVector<ExtractedLandusePolygon> polygons, int landuseKey);
    void clearRealLanduse();
    bool hasRealLanduse() const { return !realLanduse_.isEmpty(); }
    // 注入节点分类表（供设施图标分类与详情一致）以及外部真实同步地点（经严格景区范围裁剪后存入 VectorTile）
    void setNodeCategories(QHash<int, QString> categories);
    void setSyncedPlaces(QVector<SyncedMapPlace> places);
    void clearSyncedPlaces();
    void clear();

    const QRectF& worldRect() const { return worldRect_; }

    // 取一张瓦片：先内存 -> 磁盘 -> 即时生成，并回填缓存
    bool tile(int zoom, int tx, int ty, VectorTile* out, bool* fromDisk, bool* fromMemory);

    // 某层级的瓦片在场景坐标中占据的矩形
    QRectF tileRect(int zoom, int tx, int ty) const;

    // 生成（不读写缓存）——供离线预生成工具与单元测试直接调用
    VectorTile buildTile(int zoom, int tx, int ty) const;

    void setDiskCacheDir(const QString& dir) { diskDir_ = dir; }
    QString diskCacheDir() const { return diskDir_; }

    static QString cacheFileName(const QString& layerKey, int z, int x, int y);

    int memoryTileCount() const { return static_cast<int>(lru_.size()); }

private:
    static constexpr int kMaxMemoryTiles = 128;

    void touch(const QString& key);

    const ts::DirectedGraph* graph_ = nullptr;
    QRectF worldRect_;
    int graphKey_ = -1;
    QVector<ExtractedLandusePolygon> realLanduse_;
    int landuseKey_ = -1;
    QHash<int, QString> nodeCategories_;
    QVector<SyncedMapPlace> syncedPlaces_;
    QString diskDir_ = QStringLiteral("cache/tiles_v");
    QHash<QString, VectorTile> memory_;
    std::list<QString> lru_;  // front = 最近使用
};

}  // namespace travel::ui
