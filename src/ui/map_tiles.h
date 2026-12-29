// src/ui/map_tiles.h
// 高德瓦片底图的公共底座：站点中心经纬度表、WGS-84 -> GCJ-02 纠偏、
// 经纬度 <-> 瓦片分数坐标、瓦片 URL 模板与缓存文件名。
//
// 导航页（MapView）与周边设施小地图（NearbyMapWidget）共用本模块，
// 保证两者底图同源、缩放层级一致、磁盘缓存可互相复用（cache/tiles）。
#pragma once

#include <QString>

#include "storage/dataset.h"

namespace travel::ui {

// 站点中心（统一存标准 WGS-84，使用时再转 GCJ-02 对齐高德瓦片）
struct SiteGeo {
    double lat = 0.0;
    double lon = 0.0;
    int zoom = 16;
    int gridX = 4;  // 默认 4x3（城市/校园），自然山水/湖泊/古城/大型园区可扩展至 6x5 ~ 10x8 以容纳完整景区
    int gridY = 3;
};

SiteGeo siteGeoFor(const ts::SiteInfo& info);

// 将景点目录或外部入口传入的「名称 + 地区 + WGS-84 坐标」精准匹配到内置预置园区（0..siteCount()-1）。
// 命中后返回站点索引，使推荐/检索双击跳转与导航页已修正的完整地图严格一致；未命中返回 -1。
int matchPresetSiteIndex(const QString& name,
                         const QString& region,
                         double wgsLat,
                         double wgsLon,
                         bool isCampus);

// 精确中国国测局坐标系纠偏（精度 < 2 米）
void wgs84ToGcj02(double wgsLat, double wgsLon, double& gcjLat, double& gcjLon);

// 经纬度 -> 分数瓦片坐标（整数部分是瓦片号，小数部分是该瓦片内的比例位置）
void latLonToFracTileXY(double lat, double lon, int zoom, double& fx, double& fy);

// 指定层级下 1 像素代表多少米（墨卡托，按纬度收缩）
double metersPerPixel(double gcjLat, int zoom);

// 高德瓦片 URL：平面矢量图 / 卫星影像 / 卫星标注层 / 纯地名标注层 / 路网提取层
QString amapVectorTileUrl(int x, int y, int z, int serverIdx);
QString amapSatelliteTileUrl(int x, int y, int z, int serverIdx);
QString amapLabelTileUrl(int x, int y, int z, int serverIdx);
QString amapPoiLabelTileUrl(int x, int y, int z, int serverIdx);
QString amapRoadTileUrl(int x, int y, int z, int serverIdx);

// 自建服务器瓦片代理 URL（配置了服务器时优先走 http://<server>/api/tiles/<layer>/<z>/<x>/<y>.png，
// 服务器不可达时由调用方自动回退到高德直连 URL）
void setTileProxyBaseUrl(const QString& baseUrl);
QString serverTileUrl(const QString& layerKey, int x, int y, int z);

// 磁盘缓存路径（相对工作目录，与导航页共用）
QString tileCachePath(const QString& layerKey, int z, int x, int y);

// 瓦片缓存治理：超过上限就按「最久未使用」删到 70%。
//
// 瓦片缓存此前只写不清——用户每切一个站点就会拉一批新瓦片，来回浏览几十个
// 站点后磁盘上能攒出几十万张键值永远不再访问的图（单张约 25 KB）。
// 这里设一个上限兜住，超出后按文件修改时间淘汰最旧的那批。
//
// 扫目录是 O(n) 操作，所以内部做了调用计数：每 64 次调用才真正执行一次，
// 单张瓦片写入的开销不受影响。
void pruneTileCacheIfNeeded(int maxFiles = 12000);

}  // namespace travel::ui
